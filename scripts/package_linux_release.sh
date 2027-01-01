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

    echo "--- Tarball Xvfb (XCB) launch without a window size, a tier or a log path, screenshot, and forced Vulkan failure checks ---"
    NOARG_HOME="$STAGE_ROOT/noarg-home"
    NOARG_LOG="$NOARG_HOME/.local/share/procedural-dungeons/startup.log"
    NOARG_OUT="$STAGE_ROOT/noarg.out"
    NOARG_ERR="$STAGE_ROOT/noarg.err"
    NOARG_PIDFILE="$STAGE_ROOT/noarg.pid"
    mkdir -p "$NOARG_HOME"
    xvfb-run -a -s "-screen 0 1280x720x24" env \
        HOME="$NOARG_HOME" \
        XDG_DATA_HOME="$NOARG_HOME/.local/share" \
        LP_NUM_THREADS=2 \
        ISLWE_PLATFORM_BACKEND=xcb \
        ISLWE_ALSA_DEVICE=null \
        ISLWE_VK_VALIDATION=1 \
        ISLWE_REQUIRE_VK_VALIDATION=1 \
        ISLWE_NO_MESSAGEBOX=1 \
        sh -c 'echo $$ > "$1"; exec "$2" --seed 42 >"$3" 2>"$4"' _ "$NOARG_PIDFILE" "$DIST/bin/islwe_game" "$NOARG_OUT" "$NOARG_ERR" &
    NOARG_WRAPPER_PID=$!

    SAW_FIRST_FRAME=0
    for _ in $(seq 1 180); do
        if [ -f "$NOARG_LOG" ] && grep -Eq 'phase=first_frame[[:space:]]+status=ok' "$NOARG_LOG"; then
            SAW_FIRST_FRAME=1
            break
        fi
        if ! kill -0 "$NOARG_WRAPPER_PID" 2>/dev/null; then
            break
        fi
        sleep 0.25
    done
    if [ "$SAW_FIRST_FRAME" -ne 1 ]; then
        kill "$NOARG_WRAPPER_PID" 2>/dev/null || true
        [ -f "$NOARG_PIDFILE" ] && kill -TERM "$(cat "$NOARG_PIDFILE")" 2>/dev/null || true
        wait "$NOARG_WRAPPER_PID" 2>/dev/null || true
        echo "ERROR: Linux no-arg islwe_game did not reach phase=first_frame status=ok" >&2
        [ -f "$NOARG_LOG" ] && cat "$NOARG_LOG" >&2
        [ -f "$NOARG_ERR" ] && cat "$NOARG_ERR" >&2
        exit 1
    fi
    sleep 0.2
    GAME_PID="$(cat "$NOARG_PIDFILE")"
    kill -TERM "$GAME_PID"
    wait "$NOARG_WRAPPER_PID"
    cat "$NOARG_LOG" >&2
    cat "$NOARG_ERR" >&2
    python3 "$REPO_ROOT/scripts/verify_packaged_launch.py" \
        --check-log "$NOARG_LOG" \
        --stdout-log "$NOARG_OUT" \
        --stderr-log "$NOARG_ERR" \
        --expect-backend xcb \
        --expect-tier low \
        --expect-exit-code 0 \
        --min-frames 1 \
        --require-validation-layer \
        --forbid-validation-errors \
        --forbid-smoke-stdout

    SHOT_LOG="$STAGE_ROOT/xcb_shot.log"
    SHOT_OUT="$STAGE_ROOT/xcb_shot.out"
    SHOT_ERR="$STAGE_ROOT/xcb_shot.err"
    SHOT_BMP="$STAGE_ROOT/xcb_shot.bmp"
    xvfb-run -a -s "-screen 0 1280x720x24" env \
        LP_NUM_THREADS=2 \
        ISLWE_PLATFORM_BACKEND=xcb \
        ISLWE_ALSA_DEVICE=null \
        ISLWE_NO_MESSAGEBOX=1 \
        ISLWE_STARTUP_LOG="$SHOT_LOG" \
        sh -c 'exec "$1" --frames 4 --seed 42 --screenshot "$2" >"$3" 2>"$4"' _ "$DIST/play_game.sh" "$SHOT_BMP" "$SHOT_OUT" "$SHOT_ERR"
    cat "$SHOT_ERR" >&2
    python3 "$REPO_ROOT/scripts/verify_packaged_launch.py" \
        --check-log "$SHOT_LOG" \
        --stdout-log "$SHOT_OUT" \
        --stderr-log "$SHOT_ERR" \
        --check-bmp "$SHOT_BMP" \
        --expect-backend xcb \
        --expect-tier low \
        --expect-scene-width 968 \
        --expect-scene-height 605 \
        --expect-exit-code 0 \
        --exact-frames 4

    FAIL_LOG="$STAGE_ROOT/xcb_fail.log"
    FAIL_OUT="$STAGE_ROOT/xcb_fail.out"
    FAIL_ERR="$STAGE_ROOT/xcb_fail.err"
    BAD_ICD="$STAGE_ROOT/nonexistent_icd.json"
    set +e
    xvfb-run -a -s "-screen 0 1280x720x24" env \
        LP_NUM_THREADS=2 \
        ISLWE_PLATFORM_BACKEND=xcb \
        ISLWE_ALSA_DEVICE=null \
        ISLWE_NO_MESSAGEBOX=1 \
        ISLWE_STARTUP_LOG="$FAIL_LOG" \
        VK_DRIVER_FILES="$BAD_ICD" \
        VK_ICD_FILENAMES="$BAD_ICD" \
        sh -c 'exec "$1" >"$2" 2>"$3"' _ "$DIST/bin/islwe_game" "$FAIL_OUT" "$FAIL_ERR"
    FAIL_RC=$?
    set -e
    cat "$FAIL_LOG" >&2 || true
    cat "$FAIL_ERR" >&2 || true
    if [ "$FAIL_RC" -eq 0 ]; then
        echo "ERROR: expected non-zero exit code for forced invalid Vulkan ICD" >&2
        exit 1
    fi
    python3 "$REPO_ROOT/scripts/verify_packaged_launch.py" \
        --check-failure-log "$FAIL_LOG" \
        --stderr-log "$FAIL_ERR" \
        --expect-error-phase vulkan_instance \
        --expect-error-message "No Vulkan driver was found"

    echo "--- Tarball Xvfb (XCB) explicit --tier high override check ---"
    TIER_HIGH_LOG="$STAGE_ROOT/xcb_tier_high.log"
    TIER_HIGH_OUT="$STAGE_ROOT/xcb_tier_high.out"
    TIER_HIGH_ERR="$STAGE_ROOT/xcb_tier_high.err"
    xvfb-run -a -s "-screen 0 1280x720x24" env \
        LP_NUM_THREADS=2 \
        ISLWE_PLATFORM_BACKEND=xcb \
        ISLWE_ALSA_DEVICE=null \
        ISLWE_NO_MESSAGEBOX=1 \
        ISLWE_STARTUP_LOG="$TIER_HIGH_LOG" \
        sh -c 'exec "$1" --frames 2 --seed 42 --tier high >"$2" 2>"$3"' _ "$DIST/play_game.sh" "$TIER_HIGH_OUT" "$TIER_HIGH_ERR"
    cat "$TIER_HIGH_ERR" >&2
    python3 "$REPO_ROOT/scripts/verify_packaged_launch.py" \
        --check-log "$TIER_HIGH_LOG" \
        --stdout-log "$TIER_HIGH_OUT" \
        --stderr-log "$TIER_HIGH_ERR" \
        --expect-backend xcb \
        --expect-tier high \
        --expect-exit-code 0 \
        --exact-frames 2

    echo "--- Tarball Xvfb (XCB) 600-frame loopback QA playtest (spawn clearance + creature hammer hit) ---"
    python3 "$REPO_ROOT/scripts/verify_linux_loopback_playtest.py" --self-test
    xvfb-run -a -s "-screen 0 1280x720x24" env \
        LP_NUM_THREADS=4 \
        ISLWE_PLATFORM_BACKEND=xcb \
        ISLWE_ALSA_DEVICE=null \
        ISLWE_NO_MESSAGEBOX=1 \
        python3 "$REPO_ROOT/scripts/verify_linux_loopback_playtest.py" \
            --exe "$DIST/bin/islwe_game" \
            --workdir "$DIST" \
            --startup-log "$STAGE_ROOT/playtest_600.log" \
            --out-dir "$STAGE_ROOT/playtest_600" \
            --frames 600 \
            --seed 42 \
            --force-fast-start

    echo "--- Tarball Xvfb (XCB) normal-exit quit-save + single Continue check ---"
    python3 "$REPO_ROOT/scripts/verify_packaged_quit_save.py" --self-test
    xvfb-run -a -s "-screen 0 1280x720x24" env \
        LP_NUM_THREADS=4 \
        ISLWE_PLATFORM_BACKEND=xcb \
        ISLWE_ALSA_DEVICE=null \
        ISLWE_NO_MESSAGEBOX=1 \
        python3 "$REPO_ROOT/scripts/verify_packaged_quit_save.py" \
            --exe "$DIST/bin/islwe_game" \
            --workdir "$DIST" \
            --out-dir "$STAGE_ROOT/quit_save" \
            --seed 42 \
            --force-fast-start

    echo "--- Tarball Xvfb (XCB) separate expeditions + crash recovery check ---"
    xvfb-run -a -s "-screen 0 1280x720x24" env \
        LP_NUM_THREADS=4 \
        ISLWE_PLATFORM_BACKEND=xcb \
        ISLWE_ALSA_DEVICE=null \
        ISLWE_NO_MESSAGEBOX=1 \
        python3 "$REPO_ROOT/scripts/verify_packaged_expeditions.py" \
            --exe "$DIST/bin/islwe_game" \
            --workdir "$DIST" \
            --out-dir "$STAGE_ROOT/expeditions" \
            --seed 42 \
            --force-fast-start

    echo "--- Tarball Xvfb (XCB) main menu: a world of its own for each expedition ---"
    xvfb-run -a -s "-screen 0 1280x720x24" env \
        LP_NUM_THREADS=4 \
        ISLWE_PLATFORM_BACKEND=xcb \
        ISLWE_ALSA_DEVICE=null \
        ISLWE_NO_MESSAGEBOX=1 \
        python3 "$REPO_ROOT/scripts/verify_packaged_main_menu.py" \
            --exe "$DIST/bin/islwe_game" \
            --workdir "$DIST" \
            --out-dir "$STAGE_ROOT/main_menu" \
            --force-fast-start

    echo "--- Tarball Xvfb (XCB) graphics settings survive a restart ---"
    xvfb-run -a -s "-screen 0 1280x720x24" env \
        LP_NUM_THREADS=4 \
        ISLWE_PLATFORM_BACKEND=xcb \
        ISLWE_ALSA_DEVICE=null \
        ISLWE_NO_MESSAGEBOX=1 \
        python3 "$REPO_ROOT/scripts/verify_packaged_graphics_settings.py" \
            --exe "$DIST/bin/islwe_game" \
            --workdir "$DIST" \
            --out-dir "$STAGE_ROOT/graphics_settings" \
            --seed 42 \
            --force-fast-start

    echo "--- Tarball Xvfb (XCB) first steps guide + frame time display ---"
    xvfb-run -a -s "-screen 0 1280x720x24" env \
        LP_NUM_THREADS=4 \
        ISLWE_PLATFORM_BACKEND=xcb \
        ISLWE_ALSA_DEVICE=null \
        ISLWE_NO_MESSAGEBOX=1 \
        python3 "$REPO_ROOT/scripts/verify_packaged_first_steps.py" \
            --exe "$DIST/bin/islwe_game" \
            --workdir "$DIST" \
            --out-dir "$STAGE_ROOT/first_steps" \
            --seed 42 \
            --force-fast-start

    echo "--- Tarball Xvfb (XCB) a wounded creature after saving and loading ---"
    xvfb-run -a -s "-screen 0 1280x720x24" env \
        LP_NUM_THREADS=4 \
        ISLWE_PLATFORM_BACKEND=xcb \
        ISLWE_ALSA_DEVICE=null \
        ISLWE_NO_MESSAGEBOX=1 \
        python3 "$REPO_ROOT/scripts/verify_packaged_wounds_stay.py" \
            --exe "$DIST/bin/islwe_game" \
            --workdir "$DIST" \
            --out-dir "$STAGE_ROOT/wounds_stay" \
            --seed 42 \
            --force-fast-start

    echo "--- Tarball Xvfb (XCB) start screen, start options and world files ---"
    xvfb-run -a -s "-screen 0 1280x720x24" env \
        LP_NUM_THREADS=4 \
        ISLWE_PLATFORM_BACKEND=xcb \
        ISLWE_ALSA_DEVICE=null \
        ISLWE_NO_MESSAGEBOX=1 \
        python3 "$REPO_ROOT/scripts/verify_packaged_start_options.py" \
            --exe "$DIST/bin/islwe_game" \
            --workdir "$DIST" \
            --out-dir "$STAGE_ROOT/start_options" \
            --seed 42 \
            --force-fast-start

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
