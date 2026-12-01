#!/bin/bash
# scripts/test_hpfs_driver.sh - tests the HPFS driver (fs/hpfs/hpfs.c) on
# the build machine: builds a fixture volume with scripts/mkhpfs.py (the
# repo's own HPFS builder - fnode/anode/dnode B-trees, bitmaps, directory
# band), compiles tests/hpfs_harness.c with the driver's own sources plus
# vfs.c and os2_api.c, runs the COPY/REN/DEL/MD/RD sequence through the
# OS/2 API, then verifies the final volume with scripts/hpfsck.py - the
# repo's own checker, which shares no code with the driver it judges.
#
# Usage: scripts/test_hpfs_driver.sh

set -e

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

echo "=== Fixture: an HPFS volume (scripts/mkhpfs.py, 8 MB) ==="
SRC="$WORK/src"
mkdir -p "$SRC/DOCS"
SNIPPET="PMSHELL.EXE"
printf 'REM test card\r\nPROTSHELL=C:\\OS2\\%s\r\nSET PATH=C:\\OS2;C:\\\r\n' "$SNIPPET" > "$SRC/CONFIG.SYS"
printf 'test fixture\r\n' > "$SRC/README.TXT"
printf 'in a subdirectory\r\n' > "$SRC/DOCS/NOTE.TXT"
IMG="$WORK/volume.img"
python3 "$ROOT/scripts/mkhpfs.py" "$IMG" --size 8M --from "$SRC" --label OS2

echo
echo "=== Compiling hpfs_harness with the driver (host compiler: $CC) ==="
# -idirafter, not -I: kernel/include has freestanding stand-ins for libc
# headers that must not shadow the system's (see test_ext4_driver.sh).
# OS2_API_SKIP_LAZY_INIT: the harness mounts the fixture itself.
"$CC" -std=c11 -Wall -Wextra -fno-builtin \
    -DOS2_API_SKIP_LAZY_INIT \
    -idirafter "$ROOT/kernel/include" \
    -idirafter "$ROOT/os2api" \
    -idirafter "$ROOT/fs/hpfs" \
    -o "$WORK/hpfs_harness" \
    "$ROOT/tests/hpfs_harness.c" \
    "$ROOT/fs/hpfs/hpfs.c" \
    "$ROOT/kernel/src/vfs.c" \
    "$ROOT/kernel/src/string.c" \
    "$ROOT/kernel/src/kprintf.c" \
    "$ROOT/kernel/src/mem.c" \
    "$ROOT/os2api/os2_api.c"

echo
echo "=== Running the COPY/REN/DEL/MD/RD sequence ==="
set +e
"$WORK/hpfs_harness" "$IMG" "$SNIPPET"
HRC=$?
set -e
RC=0
[ $HRC -eq 0 ] || RC=1

echo
echo "=== Oracle: scripts/hpfsck.py on the final volume ==="
python3 "$ROOT/scripts/hpfsck.py" "$IMG" || RC=1

# content checks: what the sequence kept must carry the right content,
# what it deleted must be gone (hpfsck exits 1 and says "not found")
CAT_SNIPPET="$(python3 "$ROOT/scripts/hpfsck.py" "$IMG" --cat /MOVED.SYS 2>/dev/null)"
printf '%s' "$CAT_SNIPPET" | grep -q "$SNIPPET" \
    || { echo "CHECK FAIL: MOVED.SYS (the REN target) is missing or differs"; RC=1; }
CAT_DOC="$(python3 "$ROOT/scripts/hpfsck.py" "$IMG" --cat /DOCS/NOTE.TXT 2>/dev/null)"
printf '%s' "$CAT_DOC" | grep -q "subdirectory" \
    || { echo "CHECK FAIL: DOCS/NOTE.TXT is missing or differs"; RC=1; }
for GONE in /COPY1.SYS /COPY2.SYS /WORK/INSIDE.TXT; do
    python3 "$ROOT/scripts/hpfsck.py" "$IMG" --cat "$GONE" >/dev/null 2>&1 \
        && { echo "CHECK FAIL: $GONE still readable (the DEL never landed)"; RC=1; }
done
python3 "$ROOT/scripts/hpfsck.py" "$IMG" --cat /CONFIG.SYS 2>/dev/null | grep -q "$SNIPPET" \
    || { echo "CHECK FAIL: CONFIG.SYS is missing or changed"; RC=1; }
[ $RC -eq 0 ] && echo "hpfsck content checks: kept files intact, deletions landed"

if [ $RC -eq 0 ]; then
    echo
    echo "RESULT: PASS (harness + hpfsck)"
    exit 0
else
    echo
    echo "RESULT: FAIL"
    exit 1
fi
