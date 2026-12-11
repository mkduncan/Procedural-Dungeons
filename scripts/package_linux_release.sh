#!/usr/bin/env bash
set -euo pipefail

# Stage, package, checksum, and smoke-test a Linux x64 release tarball.
# Usage: scripts/package_linux_release.sh <build_dir> <tag> <out_dir> [--smoke-test]

if [ "$#" -lt 3 ]; then
    echo "Usage: $0 <build_dir> <tag> <out_dir> [--smoke-test]" >&2
    exit 2
fi

BUILD_DIR="$1"
TAG="$2"
OUT_DIR="$3"
SMOKE_TEST="${4:-}"

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PROJ_VER="$(sed -nE 's/^project\(ISLWE[[:space:]]+VERSION[[:space:]]+([0-9]+\.[0-9]+\.[0-9]+).*/\1/p' "$REPO_ROOT/CMakeLists.txt" | head -n1)"
if [ -z "$PROJ_VER" ]; then
    echo "ERROR: could not parse project version from CMakeLists.txt" >&2
    exit 1
fi

STAGE_ROOT="$(mktemp -d)"
trap 'rm -rf "$STAGE_ROOT"' EXIT

PKG_DIR="$STAGE_ROOT/Procedural-Dungeons-${TAG}-linux-x64"
mkdir -p "$PKG_DIR/bin" "$PKG_DIR/docs" "$OUT_DIR"

EXES=(
    "apps/islwe_game/islwe_game"
    "apps/islwe_showcase/islwe_showcase"
    "apps/islwe_editor/islwe_editor"
    "apps/islwe_headless/islwe_headless"
    "apps/islwe_worldtool/islwe_worldtool"
    "apps/islwe_mediagen/islwe_mediagen"
    "apps/islwe_assetc/islwe_assetc"
    "apps/islwe_bench/islwe_bench"
)

for rel in "${EXES[@]}"; do
    exe="$BUILD_DIR/$rel"
    if [ ! -x "$exe" ]; then
        echo "ERROR: missing executable $exe" >&2
        exit 1
    fi
    vout="$("$exe" --version)"
    echo "$vout"
    if ! printf '%s' "$vout" | grep -Fq "$PROJ_VER"; then
        echo "ERROR: $exe reported '$vout', expected version $PROJ_VER" >&2
        exit 1
    fi
    cp "$exe" "$PKG_DIR/bin/"
done

for f in README.md LICENSE CHANGELOG.md; do
    if [ -f "$REPO_ROOT/$f" ]; then
        cp "$REPO_ROOT/$f" "$PKG_DIR/"
    fi
done
if [ -f "$REPO_ROOT/third_party/THIRD_PARTY_NOTICES.md" ]; then
    cp "$REPO_ROOT/third_party/THIRD_PARTY_NOTICES.md" "$PKG_DIR/THIRD_PARTY_NOTICES.md"
fi
if [ -f "$BUILD_DIR/build_manifest.json" ]; then
    cp "$BUILD_DIR/build_manifest.json" "$PKG_DIR/build_manifest.json"
fi
for d in ARCHITECTURE.md CONTROLS.md STATUS.md REPLAY_FORMAT.md; do
    if [ -f "$REPO_ROOT/docs/$d" ]; then
        cp "$REPO_ROOT/docs/$d" "$PKG_DIR/docs/"
    fi
done

cat > "$PKG_DIR/play_game.sh" <<'EOF'
#!/usr/bin/env sh
set -eu
SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
exec "$SCRIPT_DIR/bin/islwe_game" --play "$@"
EOF

cat > "$PKG_DIR/open_showcase.sh" <<'EOF'
#!/usr/bin/env sh
set -eu
SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
exec "$SCRIPT_DIR/bin/islwe_showcase" "$@"
EOF

cat > "$PKG_DIR/open_editor.sh" <<'EOF'
#!/usr/bin/env sh
set -eu
SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
exec "$SCRIPT_DIR/bin/islwe_editor" --ui "$@"
EOF

chmod +x "$PKG_DIR/play_game.sh" "$PKG_DIR/open_showcase.sh" "$PKG_DIR/open_editor.sh" "$PKG_DIR/bin/"*

echo "=== Auditing Linux release shared-library dependencies (ldd allowlist) ==="
ALLOW_RE='^(linux-vdso|ld-linux(-[a-zA-Z0-9-]+)?|libc|libm|libstdc\+\+|libgcc_s|libpthread|libdl|librt|libvulkan|libwayland-client|libffi|libxcb|libXau|libXdmcp|libbsd|libmd|libasound)(\.so|$)'
for bin in "$PKG_DIR/bin/"*; do
    ldd_out="$(ldd "$bin")"
    if printf '%s\n' "$ldd_out" | grep -q 'not found'; then
        echo "ERROR: unresolved shared library in $bin:" >&2
        printf '%s\n' "$ldd_out" >&2
        exit 1
    fi
    while IFS= read -r line; do
        lib="$(printf '%s\n' "$line" | awk '{print $1}' | sed -E 's#^.*/##')"
        [ -z "$lib" ] && continue
        if ! printf '%s' "$lib" | grep -Eq "$ALLOW_RE"; then
            echo "ERROR: disallowed shared library '$lib' linked by $bin" >&2
            printf '%s\n' "$ldd_out" >&2
            exit 1
        fi
    done <<< "$ldd_out"
done
echo "OK: all packaged Linux binaries link strictly against documented system libraries."

TARBALL_NAME="Procedural-Dungeons-${TAG}-linux-x64.tar.gz"
TARBALL_PATH="$OUT_DIR/$TARBALL_NAME"
tar -C "$STAGE_ROOT" -czf "$TARBALL_PATH" "Procedural-Dungeons-${TAG}-linux-x64"

(cd "$OUT_DIR" && sha256sum "$TARBALL_NAME" > "SHA256SUMS-linux-x64.txt")
cat "$OUT_DIR/SHA256SUMS-linux-x64.txt"

if [ "$SMOKE_TEST" = "--smoke-test" ]; then
    echo "=== Smoke-testing extracted Linux release tarball ==="
    UNPACK_DIR="$STAGE_ROOT/unpacked"
    mkdir -p "$UNPACK_DIR"
    tar -C "$UNPACK_DIR" -xzf "$TARBALL_PATH"
    DIST="$UNPACK_DIR/Procedural-Dungeons-${TAG}-linux-x64"

    for bin in "$DIST/bin/"*; do
        "$bin" --version
        "$bin" --help >/dev/null
    done
    "$DIST/bin/islwe_game" --smoke
    "$DIST/bin/islwe_headless" genesis --seed 42 --years 200 >/dev/null

    echo "--- Tarball Xvfb (XCB) launcher check ---"
    for entry in "play_game.sh:--frames 2 --seed 42" "open_showcase.sh:--frames 2" "open_editor.sh:--frames 2"; do
        script="${entry%%:*}"
        flags="${entry#*:}"
        errlog="$STAGE_ROOT/xcb_${script}.err"
        # shellcheck disable=SC2086
        xvfb-run -a -s "-screen 0 1280x720x24" env LP_NUM_THREADS=2 ISLWE_PLATFORM_BACKEND=xcb ISLWE_ALSA_DEVICE=null \
            "$DIST/$script" $flags >"$errlog" 2>&1
        cat "$errlog" >&2
        grep -Eq '^\[Procedural Dungeons( Showcase| Editor)?\] platform_backend=xcb([[:space:]]|$)' "$errlog"
    done

    echo "--- Tarball headless Weston (Wayland xdg-shell) launcher check ---"
    WL_DIR="$STAGE_ROOT/wl-runtime"
    mkdir -p "$WL_DIR" && chmod 700 "$WL_DIR"
    export XDG_RUNTIME_DIR="$WL_DIR"
    weston --backend=headless --no-config --socket=wayland-islwe-pkg --width=1280 --height=720 --idle-time=0 > "$STAGE_ROOT/weston.log" 2>&1 &
    WESTON_PID=$!
    cleanup_all() {
        kill "$WESTON_PID" 2>/dev/null || true
        wait "$WESTON_PID" 2>/dev/null || true
        rm -rf "$STAGE_ROOT"
    }
    trap cleanup_all EXIT

    for _ in $(seq 1 50); do
        [ -S "$XDG_RUNTIME_DIR/wayland-islwe-pkg" ] && break
        sleep 0.1
    done
    if [ ! -S "$XDG_RUNTIME_DIR/wayland-islwe-pkg" ]; then
        cat "$STAGE_ROOT/weston.log" >&2
        exit 1
    fi

    for entry in "play_game.sh:--frames 2 --seed 42" "open_showcase.sh:--frames 2" "open_editor.sh:--frames 2"; do
        script="${entry%%:*}"
        flags="${entry#*:}"
        errlog="$STAGE_ROOT/wl_${script}.err"
        # shellcheck disable=SC2086
        WAYLAND_DISPLAY=wayland-islwe-pkg LP_NUM_THREADS=2 ISLWE_PLATFORM_BACKEND=wayland ISLWE_ALSA_DEVICE=null \
            "$DIST/$script" $flags >"$errlog" 2>&1
        cat "$errlog" >&2
        grep -Eq '^\[Procedural Dungeons( Showcase| Editor)?\] platform_backend=wayland([[:space:]]|$)' "$errlog"
    done

    kill "$WESTON_PID" 2>/dev/null || true
    wait "$WESTON_PID" 2>/dev/null || true
    echo "OK: Linux release tarball passed XCB and Wayland xdg-shell smoke tests."
fi
