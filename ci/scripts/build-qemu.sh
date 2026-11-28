#!/usr/bin/env bash
# Configures and builds the QEMU-target os24arm kernel image
# (os2warp.img) and an ISO holding it (os2warp-arm64.iso). The ISO isn't
# bootable: there's no EFI loader, so QEMU boots os2warp.img with -kernel.
#
# Usage: build-qemu.sh [build-dir]
# Env:   CC (default: clang) - the clang binary to build with; on a
#        Debian/Ubuntu CI runner set this to the versioned package name
#        (e.g. clang-17) installed by install-deps-linux.sh.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
BUILD_DIR="${1:-${REPO_ROOT}/build}"
CC="${CC:-clang}"

NPROC="$(command -v nproc >/dev/null 2>&1 && nproc || sysctl -n hw.ncpu)"

echo "==> Configuring (compiler: ${CC}, build dir: ${BUILD_DIR})"
cmake -S "${REPO_ROOT}" -B "${BUILD_DIR}" \
    -DCMAKE_C_COMPILER="${CC}" \
    -DCMAKE_ASM_COMPILER="${CC}"

echo "==> Building os2warp.img"
cmake --build "${BUILD_DIR}" --target os2warp.img -j"${NPROC}"

echo "==> Building os2warp-arm64.iso"
cmake --build "${BUILD_DIR}" --target iso -j"${NPROC}"

echo ""
echo "Kernel image: ${BUILD_DIR}/os2warp.img"
echo "ISO image:    ${BUILD_DIR}/os2warp-arm64.iso"
