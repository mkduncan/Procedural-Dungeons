#!/usr/bin/env bash
set -euo pipefail

# Install Ubuntu packages with optional archive caching, bounded timeouts,
# and automatic fallback to a second mirror.

run_as_root() {
    local sudo_bin="${APT_RESILIENT_SUDO_BIN-sudo}"
    if [[ -n "$sudo_bin" ]]; then
        "$sudo_bin" "$@"
    else
        "$@"
    fi
}

cleanup_cache_dir() {
    local cache_dir="${1:-}"
    if [[ -z "$cache_dir" || ! -d "$cache_dir" ]]; then
        return 0
    fi
    local uid gid
    uid="$(id -u)"
    gid="$(id -g)"
    run_as_root rm -f "$cache_dir/lock" || true
    if [[ -d "$cache_dir/partial" ]]; then
        run_as_root rm -rf "$cache_dir/partial"/* || true
    fi
    run_as_root chown -R "${uid}:${gid}" "$cache_dir" || true
}

detect_arch() {
    if [[ -n "${APT_RESILIENT_ARCH:-}" ]]; then
        printf '%s\n' "$APT_RESILIENT_ARCH"
        return 0
    fi
    dpkg --print-architecture
}

detect_codename() {
    if [[ -n "${APT_RESILIENT_CODENAME:-}" ]]; then
        printf '%s\n' "$APT_RESILIENT_CODENAME"
        return 0
    fi
    if [[ -r /etc/os-release ]]; then
        local val=""
        val="$(grep -E '^VERSION_CODENAME=' /etc/os-release | head -n1 | cut -d= -f2- | tr -d '"' || true)"
        if [[ -n "$val" ]]; then
            printf '%s\n' "$val"
            return 0
        fi
    fi
    printf 'noble\n'
}

read_sources_hint() {
    if [[ -n "${APT_RESILIENT_SOURCES_HINT+x}" ]]; then
        printf '%s\n' "$APT_RESILIENT_SOURCES_HINT"
        return 0
    fi
    local text=""
    if [[ -r /etc/apt/sources.list ]]; then
        text+="$(cat /etc/apt/sources.list)"$'\n'
    fi
    if [[ -d /etc/apt/sources.list.d ]]; then
        local f
        for f in /etc/apt/sources.list.d/*; do
            if [[ -r "$f" ]]; then
                text+="$(cat "$f")"$'\n'
            fi
        done
    fi
    printf '%s\n' "$text"
}

write_fallback_sources() {
    local out_file="$1"
    local arch="$2"
    local codename="$3"
    local hint="$4"
    local comps="main restricted universe multiverse"

    if [[ "$arch" == "arm64" ]]; then
        local mirror="http://ports.ubuntu.com/ubuntu-ports"
        if [[ "$hint" != *"azure."* && "$hint" == *"ports.ubuntu.com"* ]]; then
            mirror="https://mirrors.edge.kernel.org/ubuntu-ports"
        fi
        cat >"$out_file" <<EOF
deb ${mirror} ${codename} ${comps}
deb ${mirror} ${codename}-updates ${comps}
deb ${mirror} ${codename}-backports ${comps}
deb ${mirror} ${codename}-security ${comps}
EOF
        printf '%s\n' "$mirror"
    else
        if [[ "$hint" != *"azure."* && "$hint" == *"archive.ubuntu.com"* ]]; then
            local mirror="https://mirrors.edge.kernel.org/ubuntu"
            cat >"$out_file" <<EOF
deb ${mirror} ${codename} ${comps}
deb ${mirror} ${codename}-updates ${comps}
deb ${mirror} ${codename}-backports ${comps}
deb ${mirror} ${codename}-security ${comps}
EOF
            printf '%s\n' "$mirror"
        else
            local mirror="http://archive.ubuntu.com/ubuntu"
            local sec_mirror="http://security.ubuntu.com/ubuntu"
            cat >"$out_file" <<EOF
deb ${mirror} ${codename} ${comps}
deb ${mirror} ${codename}-updates ${comps}
deb ${mirror} ${codename}-backports ${comps}
deb ${sec_mirror} ${codename}-security ${comps}
EOF
            printf '%s (+ %s)\n' "$mirror" "$sec_mirror"
        fi
    fi
}

run_self_test() {
    local tmpdir
    tmpdir="$(mktemp -d)"
    trap 'rm -rf "$tmpdir"' RETURN

    local mock_apt="${tmpdir}/mock_apt.sh"
    local call_log="${tmpdir}/calls.log"
    local sources_log="${tmpdir}/sources.log"

    cat >"$mock_apt" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
printf 'ARGS:%s\n' "$*" >>"$MOCK_CALL_LOG"
for arg in "$@"; do
    if [[ "$arg" == Dir::Etc::sourcelist=* ]]; then
        src="${arg#Dir::Etc::sourcelist=}"
        if [[ -r "$src" ]]; then
            {
                printf '===SOURCES===\n'
                cat "$src"
            } >>"$MOCK_SOURCES_LOG"
        fi
    fi
done
case "${MOCK_MODE}" in
    primary_ok)
        exit 0
        ;;
    primary_timeout_then_ok)
        if [[ "$*" == *"Dir::Etc::sourcelist="* ]]; then
            exit 0
        fi
        exit 124
        ;;
    primary_err_then_ok)
        if [[ "$*" == *"Dir::Etc::sourcelist="* ]]; then
            exit 0
        fi
        exit 100
        ;;
    both_fail)
        exit 100
        ;;
    *)
        exit 99
        ;;
esac
EOF
    chmod +x "$mock_apt"

    # Case 1: primary succeeds -> fallback never invoked
    : >"$call_log"
    : >"$sources_log"
    MOCK_MODE=primary_ok MOCK_CALL_LOG="$call_log" MOCK_SOURCES_LOG="$sources_log" \
        APT_RESILIENT_SUDO_BIN="" APT_RESILIENT_APT_BIN="$mock_apt" \
        APT_RESILIENT_ARCH="amd64" APT_RESILIENT_CODENAME="noble" \
        APT_RESILIENT_SOURCES_HINT="http://azure.archive.ubuntu.com/ubuntu" \
        APT_PRIMARY_TIMEOUT_S=10 APT_FALLBACK_TIMEOUT_S=10 \
        APT_CACHE_DIR="${tmpdir}/cache1" \
        bash "$0" ninja-build cmake
    if grep -q 'Dir::Etc::sourcelist=' "$call_log"; then
        echo "SELF-TEST FAIL (case 1): fallback invoked when primary succeeded" >&2
        exit 1
    fi

    # Case 2: primary times out (124) on amd64 Azure -> fallback to archive.ubuntu.com + security.ubuntu.com
    : >"$call_log"
    : >"$sources_log"
    MOCK_MODE=primary_timeout_then_ok MOCK_CALL_LOG="$call_log" MOCK_SOURCES_LOG="$sources_log" \
        APT_RESILIENT_SUDO_BIN="" APT_RESILIENT_APT_BIN="$mock_apt" \
        APT_RESILIENT_ARCH="amd64" APT_RESILIENT_CODENAME="noble" \
        APT_RESILIENT_SOURCES_HINT="http://azure.archive.ubuntu.com/ubuntu" \
        APT_PRIMARY_TIMEOUT_S=10 APT_FALLBACK_TIMEOUT_S=10 \
        APT_CACHE_DIR="${tmpdir}/cache2" \
        bash "$0" ninja-build cmake
    if ! grep -q 'Dir::Etc::sourcelist=' "$call_log" || ! grep -q 'Dir::Etc::sourceparts=-' "$call_log"; then
        echo "SELF-TEST FAIL (case 2): fallback flags missing" >&2
        exit 1
    fi
    if ! grep -q 'http://archive.ubuntu.com/ubuntu noble main' "$sources_log" || \
       ! grep -q 'http://security.ubuntu.com/ubuntu noble-security main' "$sources_log"; then
        echo "SELF-TEST FAIL (case 2): unexpected amd64 fallback mirrors" >&2
        cat "$sources_log" >&2
        exit 1
    fi

    # Case 3a: primary fails (100) on arm64 Azure -> fallback to ports.ubuntu.com
    : >"$call_log"
    : >"$sources_log"
    MOCK_MODE=primary_err_then_ok MOCK_CALL_LOG="$call_log" MOCK_SOURCES_LOG="$sources_log" \
        APT_RESILIENT_SUDO_BIN="" APT_RESILIENT_APT_BIN="$mock_apt" \
        APT_RESILIENT_ARCH="arm64" APT_RESILIENT_CODENAME="noble" \
        APT_RESILIENT_SOURCES_HINT="http://azure.ports.ubuntu.com/ubuntu-ports" \
        APT_PRIMARY_TIMEOUT_S=10 APT_FALLBACK_TIMEOUT_S=10 \
        bash "$0" gcc-14
    if ! grep -q 'http://ports.ubuntu.com/ubuntu-ports noble main' "$sources_log"; then
        echo "SELF-TEST FAIL (case 3a): unexpected arm64 Azure fallback mirror" >&2
        cat "$sources_log" >&2
        exit 1
    fi

    # Case 3b: primary fails (100) on arm64 ports.ubuntu.com -> fallback to mirrors.edge.kernel.org
    : >"$call_log"
    : >"$sources_log"
    MOCK_MODE=primary_err_then_ok MOCK_CALL_LOG="$call_log" MOCK_SOURCES_LOG="$sources_log" \
        APT_RESILIENT_SUDO_BIN="" APT_RESILIENT_APT_BIN="$mock_apt" \
        APT_RESILIENT_ARCH="arm64" APT_RESILIENT_CODENAME="noble" \
        APT_RESILIENT_SOURCES_HINT="http://ports.ubuntu.com/ubuntu-ports" \
        APT_PRIMARY_TIMEOUT_S=10 APT_FALLBACK_TIMEOUT_S=10 \
        bash "$0" gcc-14
    if ! grep -q 'https://mirrors.edge.kernel.org/ubuntu-ports noble main' "$sources_log"; then
        echo "SELF-TEST FAIL (case 3b): unexpected arm64 non-Azure fallback mirror" >&2
        cat "$sources_log" >&2
        exit 1
    fi

    # Case 4: both primary and fallback fail -> must exit non-zero
    : >"$call_log"
    : >"$sources_log"
    if MOCK_MODE=both_fail MOCK_CALL_LOG="$call_log" MOCK_SOURCES_LOG="$sources_log" \
        APT_RESILIENT_SUDO_BIN="" APT_RESILIENT_APT_BIN="$mock_apt" \
        APT_RESILIENT_ARCH="amd64" APT_RESILIENT_CODENAME="noble" \
        APT_RESILIENT_SOURCES_HINT="http://archive.ubuntu.com/ubuntu" \
        APT_PRIMARY_TIMEOUT_S=10 APT_FALLBACK_TIMEOUT_S=10 \
        bash "$0" ninja-build >/dev/null 2>&1; then
        echo "SELF-TEST FAIL (case 4): expected non-zero exit when both mirrors fail" >&2
        exit 1
    fi

    echo "OK: apt_install_resilient.sh --self-test passed (4/4 cases)."
}

if [[ "${1:-}" == "--self-test" ]]; then
    run_self_test
    exit 0
fi

if [[ $# -eq 0 ]]; then
    echo "Usage: bash scripts/apt_install_resilient.sh [--self-test | <pkg>...]" >&2
    exit 2
fi

APT_BIN="${APT_RESILIENT_APT_BIN:-apt-get}"
PRIMARY_TIMEOUT_S="${APT_PRIMARY_TIMEOUT_S:-240}"
FALLBACK_TIMEOUT_S="${APT_FALLBACK_TIMEOUT_S:-300}"
CACHE_DIR="${APT_CACHE_DIR:-}"

declare -a APT_OPTS=(
    -o Acquire::http::Timeout=30
    -o Acquire::https::Timeout=30
    -o Acquire::Retries=2
    -o Acquire::ForceIPv4=true
    -o DPkg::Lock::Timeout=60
)

if [[ -n "$CACHE_DIR" ]]; then
    mkdir -p "$CACHE_DIR/partial"
    APT_OPTS+=(
        -o "Dir::Cache::archives=${CACHE_DIR}"
        -o APT::Keep-Downloaded-Packages=true
    )
fi

TMP_SOURCES=""
cleanup_tmp() {
    if [[ -n "$TMP_SOURCES" && -f "$TMP_SOURCES" ]]; then
        rm -f "$TMP_SOURCES"
    fi
}
trap cleanup_tmp EXIT

run_apt_pair() {
    local t_sec="$1"
    shift
    local -a extra_opts=("$@")
    # Update and install under one timeout budget per mirror attempt.
    timeout --kill-after=15s "$t_sec" bash -c '
        set -euo pipefail
        apt_bin="$1"; shift
        sudo_bin="$1"; shift
        opt_count="$1"; shift
        declare -a opts=()
        for ((i=0; i<opt_count; ++i)); do
            opts+=("$1"); shift
        done
        if [[ -n "$sudo_bin" ]]; then
            DEBIAN_FRONTEND=noninteractive "$sudo_bin" "$apt_bin" "${opts[@]}" update
            DEBIAN_FRONTEND=noninteractive "$sudo_bin" "$apt_bin" "${opts[@]}" install -y --no-install-recommends "$@"
        else
            DEBIAN_FRONTEND=noninteractive "$apt_bin" "${opts[@]}" update
            DEBIAN_FRONTEND=noninteractive "$apt_bin" "${opts[@]}" install -y --no-install-recommends "$@"
        fi
    ' _ "$APT_BIN" "${APT_RESILIENT_SUDO_BIN-sudo}" "$((${#APT_OPTS[@]} + ${#extra_opts[@]}))" \
        "${APT_OPTS[@]}" "${extra_opts[@]}" "${PKGS[@]}"
}

declare -a PKGS=("$@")

echo "[apt_install_resilient] Attempt 1 (default runner mirror, timeout=${PRIMARY_TIMEOUT_S}s): ${PKGS[*]}"
if run_apt_pair "$PRIMARY_TIMEOUT_S"; then
    cleanup_cache_dir "$CACHE_DIR"
    echo "[apt_install_resilient] OK: installed via default runner mirror."
    exit 0
else
    rc1=$?
    echo "[apt_install_resilient] WARN: default mirror attempt failed (exit=${rc1}); switching to fallback mirror." >&2
fi

ARCH="$(detect_arch)"
CODENAME="$(detect_codename)"
HINT="$(read_sources_hint)"
TMP_SOURCES="$(mktemp)"
FALLBACK_LABEL="$(write_fallback_sources "$TMP_SOURCES" "$ARCH" "$CODENAME" "$HINT")"

echo "[apt_install_resilient] Attempt 2 (fallback ${FALLBACK_LABEL}, arch=${ARCH}, codename=${CODENAME}, timeout=${FALLBACK_TIMEOUT_S}s)"
if run_apt_pair "$FALLBACK_TIMEOUT_S" \
    -o "Dir::Etc::sourcelist=${TMP_SOURCES}" \
    -o "Dir::Etc::sourceparts=-"; then
    cleanup_cache_dir "$CACHE_DIR"
    echo "[apt_install_resilient] OK: installed via fallback mirror ${FALLBACK_LABEL}."
    exit 0
else
    rc2=$?
    cleanup_cache_dir "$CACHE_DIR"
    echo "[apt_install_resilient] ERROR: both default (exit=${rc1}) and fallback ${FALLBACK_LABEL} (exit=${rc2}) mirror attempts failed." >&2
    exit "$rc2"
fi
