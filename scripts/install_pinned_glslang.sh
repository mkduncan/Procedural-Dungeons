#!/usr/bin/env bash
set -euo pipefail

PREFIX="${1:?usage: install_pinned_glslang.sh <prefix>}"
VERSION="16.7.0"
ARCH="$(uname -m)"

X64_URL="https://github.com/KhronosGroup/glslang/releases/download/${VERSION}/glslang-${VERSION}-linux-x86_64-release.tar.gz"
X64_SHA256="d0b5b4e5c49555481787cbe609dc1852e5b3c2c077d2ff2c1c1286f2d8697b9c"

SRC_URL="https://github.com/KhronosGroup/glslang/archive/refs/tags/${VERSION}.tar.gz"
SRC_SHA256="68b6beb0d4575fdac61b0530a46a427993543124f751fd08954048b4bf6ec04e"

mkdir -p "${PREFIX}"
TMP="$(mktemp -d)"
cleanup() {
    rm -rf "${TMP}"
}
trap cleanup EXIT

case "${ARCH}" in
    x86_64|amd64)
        ARC="${TMP}/glslang-${VERSION}-linux-x86_64-release.tar.gz"
        curl -fsSL --retry 3 --retry-delay 2 -o "${ARC}" "${X64_URL}"
        echo "${X64_SHA256}  ${ARC}" | sha256sum -c -
        tar -xzf "${ARC}" -C "${PREFIX}"
        chmod +x "${PREFIX}/bin/glslangValidator"
        if [ ! -x "${PREFIX}/bin/glslangValidator" ]; then
            echo "ERROR: ${PREFIX}/bin/glslangValidator missing or not executable after extraction" >&2
            exit 1
        fi
        ;;
    aarch64|arm64)
        ARC="${TMP}/glslang-${VERSION}.tar.gz"
        curl -fsSL --retry 3 --retry-delay 2 -o "${ARC}" "${SRC_URL}"
        echo "${SRC_SHA256}  ${ARC}" | sha256sum -c -
        tar -xzf "${ARC}" -C "${TMP}"
        SRC="${TMP}/glslang-${VERSION}"
        BLD="${TMP}/build"
        cmake -S "${SRC}" -B "${BLD}" -G Ninja \
            -DCMAKE_BUILD_TYPE=Release \
            -DBUILD_EXTERNAL=OFF \
            -DENABLE_OPT=OFF \
            -DENABLE_HLSL=OFF \
            -DGLSLANG_TESTS=OFF \
            -DENABLE_GLSLANG_BINARIES=ON \
            -DGLSLANG_ENABLE_INSTALL=ON \
            -DCMAKE_INSTALL_PREFIX="${PREFIX}"
        cmake --build "${BLD}"
        cmake --install "${BLD}"
        if [ ! -e "${PREFIX}/bin/glslangValidator" ] && [ -x "${PREFIX}/bin/glslang" ]; then
            ln -sf glslang "${PREFIX}/bin/glslangValidator"
        fi
        chmod +x "${PREFIX}/bin/glslangValidator"
        if [ ! -x "${PREFIX}/bin/glslangValidator" ]; then
            echo "ERROR: ${PREFIX}/bin/glslangValidator missing after ARM64 build" >&2
            exit 1
        fi
        ;;
    *)
        echo "ERROR: Unsupported architecture '${ARCH}' for pinned glslang ${VERSION}" >&2
        exit 1
        ;;
esac

"${PREFIX}/bin/glslangValidator" --version
