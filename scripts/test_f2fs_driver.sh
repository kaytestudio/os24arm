#!/bin/bash
# scripts/test_f2fs_driver.sh - builds fs/f2fs/tests/host_harness.c with
# the driver's own sources (f2fs.c, f2fs_write.c) using the host clang and
# runs it. The harness formats its own image and checks it after an
# unmount and remount; with no fsck.f2fs here, that only shows the driver
# agrees with itself.
#
# Usage: scripts/test_f2fs_driver.sh

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

IMAGE="$WORK/f2fs_test.img"
HARNESS="$WORK/host_harness"

echo "=== Compiling host_harness with the driver (host clang) ==="
# -fno-builtin and -idirafter: as in scripts/test_ext4_driver.sh.
clang -std=c11 -Wall -Wextra -fno-builtin \
    -idirafter "$ROOT/fs/f2fs" \
    -idirafter "$ROOT/kernel/include" \
    -o "$HARNESS" \
    "$ROOT/fs/f2fs/tests/host_harness.c" \
    "$ROOT/fs/f2fs/f2fs.c" \
    "$ROOT/fs/f2fs/f2fs_write.c" \
    "$ROOT/kernel/src/string.c"

echo
echo "=== Running host_harness (formats its own image, then exercises it) ==="
set +e
"$HARNESS" "$IMAGE"
HARNESS_RC=$?
set -e

if [ $HARNESS_RC -eq 0 ]; then
    echo
    echo "RESULT: PASS (self-consistency only - no independent fsck.f2fs oracle available)"
    exit 0
else
    echo
    echo "RESULT: FAIL (harness_rc=$HARNESS_RC)"
    exit 1
fi
