#!/bin/bash
# scripts/test_ext4_driver.sh - tests the ext4 driver on the build machine:
# makes an image with mke2fs, builds fs/ext4/tests/host_harness.c with the
# driver's own sources (ext4.c, ext4_write.c) using the host compiler
# ($CC, defaulting to clang), runs
# it on the image, then checks the result with e2fsck -f and debugfs.
#
# Usage: scripts/test_ext4_driver.sh

set -e

# The compiler: $CC (CI pins clang-17), else whatever clang/cc/gcc is on PATH.
if [ -n "${CC:-}" ] && command -v "$CC" >/dev/null 2>&1; then
    :
else
    CC="$(command -v clang || command -v cc || command -v gcc)"
fi
if [ -z "$CC" ]; then
    echo "no C compiler found (clang, cc or gcc)" >&2
    exit 1
fi

# Locate e2fsprogs (same search order as scripts/mktestdisk.sh)
if command -v mkfs.ext4 >/dev/null 2>&1; then
    E2FS_BIN="$(dirname "$(command -v mkfs.ext4)")"
elif [ -x /sbin/mke2fs ]; then
    E2FS_BIN=/sbin                      # Debian/Ubuntu: sbin isn't always on PATH
elif [ -x /usr/sbin/mke2fs ]; then
    E2FS_BIN=/usr/sbin
elif [ -x /opt/homebrew/opt/e2fsprogs/sbin/mkfs.ext4 ]; then
    E2FS_BIN=/opt/homebrew/opt/e2fsprogs/sbin
elif [ -x /usr/local/opt/e2fsprogs/sbin/mkfs.ext4 ]; then
    E2FS_BIN=/usr/local/opt/e2fsprogs/sbin
else
    echo "mkfs.ext4 not found. Install with: brew install e2fsprogs" >&2
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

IMAGE="$WORK/ext4_test.img"
HARNESS="$WORK/host_harness"

echo "=== Building test image (8MB, 1024-byte blocks, no uninit_bg/metadata_csum/64bit) ==="
dd if=/dev/zero of="$IMAGE" bs=1M count=8 status=none
"$E2FS_BIN/mkfs.ext4" -F -O ^64bit,^metadata_csum,^uninit_bg -b 1024 "$IMAGE" >/dev/null
echo "Feature flags on the fresh image:"
"$E2FS_BIN/dumpe2fs" -h "$IMAGE" 2>/dev/null | grep -i "Filesystem features"

echo
echo "=== e2fsck on fresh image (sanity) ==="
"$E2FS_BIN/e2fsck" -fn "$IMAGE"

echo
echo "=== Compiling host_harness with the driver (host compiler: $CC) ==="
# -idirafter, not -I: kernel/include has freestanding stand-ins for libc
# headers (its stdint.h has no uint64_t) that must not shadow the system's;
# with -idirafter they only supply what the system lacks (vfs.h, blkdev.h,
# terminal.h, ...). -fno-builtin because a hosted build turns
# kernel/src/string.c's memset and bzero loops into calls to each other,
# which recurse forever. The kernel build passes -fno-builtin already.
"$CC" -std=c11 -Wall -Wextra -fno-builtin \
    -idirafter "$ROOT/fs/ext4" \
    -idirafter "$ROOT/kernel/include" \
    -o "$HARNESS" \
    "$ROOT/fs/ext4/tests/host_harness.c" \
    "$ROOT/fs/ext4/ext4.c" \
    "$ROOT/fs/ext4/ext4_write.c" \
    "$ROOT/kernel/src/string.c"

echo
echo "=== Running host_harness against the image ==="
set +e
"$HARNESS" "$IMAGE"
HARNESS_RC=$?
set -e

echo
echo "=== e2fsck -f on the image after the driver's writes (the real oracle) ==="
"$E2FS_BIN/e2fsck" -fy "$IMAGE"
FSCK_RC=$?

echo
echo "=== debugfs listing of what the driver wrote ==="
"$E2FS_BIN/debugfs" -R "ls -l /otherdir/moved" "$IMAGE" 2>/dev/null | head -20

if [ $HARNESS_RC -eq 0 ] && [ $FSCK_RC -eq 0 ]; then
    echo
    echo "RESULT: PASS (harness + e2fsck both clean)"
    exit 0
else
    echo
    echo "RESULT: FAIL (harness_rc=$HARNESS_RC fsck_rc=$FSCK_RC)"
    exit 1
fi
