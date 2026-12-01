#!/bin/bash
# scripts/test_fat_driver.sh - tests the FAT driver (kernel/src/fat32.c)
# on the build machine, through the same layers the kernels use (the VFS
# and the OS/2 API): builds two fixture images with the repo's own
# builders - mkfat_image.py (FAT16) and mksdcard.py's build_fat32 (FAT32)
# - compiles tests/fat_harness.c with the driver's own sources, runs the
# COPY/REN/DEL/MD/RD sequence on each, then verifies the final images
# with a python FAT walk: what the sequence kept must be there with the
# right content, what it deleted must be gone. No mtools/dosfstools
# dependency - the fixtures come from the repo.
#
# Usage: scripts/test_fat_driver.sh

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
command -v python3 >/dev/null 2>&1 || { echo "python3 not found" >&2; exit 2; }

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

SNIPPET="PMSHELL.EXE"
CONFIG="$WORK/config.sys"
printf 'REM test card\r\nPROTSHELL=C:\\OS2\\%s\r\nSET PATH=C:\\OS2;C:\\\r\n' "$SNIPPET" > "$CONFIG"
README="$WORK/readme.txt"
printf 'test fixture\r\n' > "$README"

echo "=== Fixture 1: FAT16 (scripts/mkfat_image.py, 4 MiB) ==="
FAT16="$WORK/fat16.img"
python3 "$ROOT/scripts/mkfat_image.py" "$FAT16" 4194304 \
    "CONFIG.SYS:$CONFIG" "README.TXT:$README"

echo
echo "=== Fixture 2: FAT32 (scripts/mksdcard.py build_fat32, 40 MiB) ==="
FAT32="$WORK/fat32.img"
python3 - "$FAT32" "$CONFIG" "$README" "$ROOT" <<'PY'
import sys
sys.path.insert(0, sys.argv[4] + '/scripts')
from mksdcard import build_fat32
cfg = open(sys.argv[2], 'rb').read()
rd = open(sys.argv[3], 'rb').read()
img = build_fat32({'CONFIG.SYS': cfg, 'README.TXT': rd}, 40 * 1024 * 1024 // 512)
open(sys.argv[1], 'wb').write(img)
print('FAT32 fixture: %d bytes' % len(img))
PY

echo
echo "=== Compiling fat_harness with the driver (host compiler: $CC) ==="
# -idirafter, not -I: kernel/include has freestanding stand-ins for libc
# headers that must not shadow the system's (see test_ext4_driver.sh).
# OS2_API_SKIP_LAZY_INIT: the harness mounts the fixture itself; the API's
# lazy self-mount would go looking for disk devices that do not exist here.
"$CC" -std=c11 -Wall -Wextra -fno-builtin \
    -DOS2_API_SKIP_LAZY_INIT \
    -idirafter "$ROOT/kernel/include" \
    -idirafter "$ROOT/os2api" \
    -o "$WORK/fat_harness" \
    "$ROOT/tests/fat_harness.c" \
    "$ROOT/kernel/src/vfs.c" \
    "$ROOT/kernel/src/fat32.c" \
    "$ROOT/kernel/src/string.c" \
    "$ROOT/kernel/src/kprintf.c" \
    "$ROOT/kernel/src/mem.c" \
    "$ROOT/os2api/os2_api.c"

WALK="$ROOT/scripts/test_fat_walk.py"
RC=0
for VARIANT in fat16 fat32; do
    IMG="$WORK/$VARIANT.img"
    echo
    echo "=== Running the COPY/REN/DEL/MD/RD sequence on $VARIANT ==="
    set +e
    "$WORK/fat_harness" "$IMG" "$SNIPPET" "$VARIANT"
    HRC=$?
    set -e
    echo
    echo "=== FAT walk of the final $VARIANT image (the oracle) ==="
    python3 "$WALK" "$IMG" "$VARIANT" "$CONFIG" || RC=1
    [ $HRC -eq 0 ] || RC=1
done

if [ $RC -eq 0 ]; then
    echo
    echo "RESULT: PASS (both variants, harness + FAT walk)"
    exit 0
else
    echo
    echo "RESULT: FAIL"
    exit 1
fi
