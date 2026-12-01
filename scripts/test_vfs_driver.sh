#!/bin/bash
# scripts/test_vfs_driver.sh - tests the multi-volume layers on the build
# machine: vfs.c's mount routing and os2_api.c's path resolution (the
# current directory, DosResolvePath's forms) over a whole mksdcard.py
# card (--mke2fs): FAT32 boot partition as /, ext4 as /mmc0p2, mounted
# the way storage_init does it on every board kernel. tests/vfs_harness.c
# runs CD/relative opens/cross-volume COPY through the OS/2 API; the
# oracles are the boot smokes': a python FAT walk on p1 and debugfs on
# the extracted p2.
#
# Usage: scripts/test_vfs_driver.sh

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
if command -v mke2fs >/dev/null 2>&1; then
    MKE2FS="$(command -v mke2fs)"
elif [ -x /sbin/mke2fs ]; then
    MKE2FS=/sbin/mke2fs
elif [ -x /usr/sbin/mke2fs ]; then
    MKE2FS=/usr/sbin/mke2fs
elif [ -x /opt/homebrew/opt/e2fsprogs/sbin/mke2fs ]; then
    MKE2FS=/opt/homebrew/opt/e2fsprogs/sbin/mke2fs
elif [ -x /usr/local/opt/e2fsprogs/sbin/mke2fs ]; then
    MKE2FS=/usr/local/opt/e2fsprogs/sbin/mke2fs
else
    echo "mke2fs not found. Install with: brew install e2fsprogs" >&2
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

echo "=== Fixture: a whole card (scripts/mksdcard.py --mke2fs) ==="
CARD="$WORK/card.img"
python3 "$ROOT/scripts/mksdcard.py" --mke2fs "$MKE2FS" "$CARD"

echo
echo "=== Compiling vfs_harness with the kernel's own sources (host compiler: $CC) ==="
# -idirafter, not -I: kernel/include has freestanding stand-ins for libc
# headers that must not shadow the system's (see test_ext4_driver.sh).
# OS2_API_SKIP_LAZY_INIT: the harness mounts the card's volumes itself.
"$CC" -std=c11 -Wall -Wextra -fno-builtin \
    -DOS2_API_SKIP_LAZY_INIT \
    -idirafter "$ROOT/kernel/include" \
    -idirafter "$ROOT/os2api" \
    -idirafter "$ROOT/fs/ext4" \
    -o "$WORK/vfs_harness" \
    "$ROOT/tests/vfs_harness.c" \
    "$ROOT/kernel/src/vfs.c" \
    "$ROOT/kernel/src/fat32.c" \
    "$ROOT/fs/ext4/ext4.c" \
    "$ROOT/fs/ext4/ext4_write.c" \
    "$ROOT/kernel/src/string.c" \
    "$ROOT/kernel/src/kprintf.c" \
    "$ROOT/kernel/src/mem.c" \
    "$ROOT/kernel/src/mbr.c" \
    "$ROOT/kernel/src/gpt.c" \
    "$ROOT/os2api/os2_api.c"

echo
echo "=== Running CD / relative opens / cross-volume COPY ==="
set +e
"$WORK/vfs_harness" "$CARD"
HRC=$?
set -e

echo
echo "=== Oracle 1: the FAT walk on the final p1 ==="
RC=0
P1OFF=$(python3 -c "
import struct, sys
img = open(sys.argv[1], 'rb').read(512)
print(struct.unpack_from('<I', img, 446 + 8)[0] * 512)" "$CARD")
P1CNT=$(python3 -c "
import struct, sys
img = open(sys.argv[1], 'rb').read(512)
print(struct.unpack_from('<I', img, 446 + 12)[0] * 512)" "$CARD")
dd if="$CARD" of="$WORK/p1.img" bs=512 skip=$((P1OFF / 512)) count=$((P1CNT / 512)) status=none
python3 - "$WORK/p1.img" <<'PY' || RC=1
import struct, sys
img = open(sys.argv[1], 'rb').read()
bps = struct.unpack_from('<H', img, 11)[0]
spc = img[13]; rsv = struct.unpack_from('<H', img, 14)[0]; nfats = img[16]
fat_off = rsv * bps
fat_sz = struct.unpack_from('<I', img, 36)[0]
data_off = (rsv + nfats * fat_sz) * bps
def chain(clus):
    out = []
    while True:
        out.append(clus)
        nxt = struct.unpack_from('<I', img, fat_off + clus*4)[0] & 0x0FFFFFFF
        if nxt >= 0x0FFFFFF8: return out
        clus = nxt
def data(first):
    return b''.join(img[data_off + (c-2)*spc*bps:data_off + (c-1)*spc*bps] for c in chain(first))
raw = data(struct.unpack_from('<I', img, 44)[0])
files = {}
dirs = []
for i in range(0, len(raw), 32):
    e = raw[i:i+32]
    if e[0] == 0: break
    if e[0] == 0xE5 or (e[11] & 0x08) or (e[11] & 0x0F) == 0x0F: continue
    name = (e[0:8].decode(errors='replace').rstrip() + '.' +
            e[8:11].decode(errors='replace').rstrip()).rstrip('.').upper()
    clus = (struct.unpack_from('<H', e, 20)[0] << 16) | struct.unpack_from('<H', e, 26)[0]
    if e[11] & 0x10: dirs.append((name, clus))
    else: files[name] = data(clus)[:struct.unpack_from('<I', e, 28)[0]]
for name, clus in dirs:
    sub = data(clus)
    for i in range(0, len(sub), 32):
        e = sub[i:i+32]
        if e[0] == 0: break
        if e[0] == 0xE5 or (e[11] & 0x08) or (e[11] & 0x0F) == 0x0F: continue
        n = (e[0:8].decode(errors='replace').rstrip() + '.' +
             e[8:11].decode(errors='replace').rstrip()).rstrip('.').upper()
        c = (struct.unpack_from('<H', e, 20)[0] << 16) | struct.unpack_from('<H', e, 26)[0]
        files[name + '/' + n] = data(c)[:struct.unpack_from('<I', e, 28)[0]]
assert b'QEMU RISC-V test card' in files.get('README.TXT', b''), 'README.TXT'
assert 'VFS2.TXT' not in files, 'VFS2.TXT still on the FAT (the DEL never landed)'
print('p1 walk: README.TXT intact, the deleted VFS2.TXT is gone')
PY

echo
echo "=== Oracle 2: debugfs on the extracted p2 ==="
P2OFF=$(python3 -c "
import struct, sys
img = open(sys.argv[1], 'rb').read(512)
print(struct.unpack_from('<I', img, 446 + 16 + 8)[0] * 512)" "$CARD")
P2CNT=$(python3 -c "
import struct, sys
img = open(sys.argv[1], 'rb').read(512)
print(struct.unpack_from('<I', img, 446 + 16 + 12)[0] * 512)" "$CARD")
dd if="$CARD" of="$WORK/p2.img" bs=512 skip=$((P2OFF / 512)) count=$((P2CNT / 512)) status=none
D="$(dirname "$MKE2FS")/debugfs"
command -v debugfs >/dev/null 2>&1 && D="$(command -v debugfs)"
"$D" -R "cat /HELLO.TXT" "$WORK/p2.img" 2>/dev/null | grep -q "ext4 partition" \
    || { echo "P2 FAIL: HELLO.TXT damaged"; RC=1; }
"$D" -R "cat /VFS1.TXT" "$WORK/p2.img" 2>/dev/null | grep -q "QEMU" \
    && { echo "P2 FAIL: VFS1.TXT still readable (the DEL never landed)"; RC=1; }
"$D" -R "cat /CONFIG.SYS" "$WORK/p2.img" 2>/dev/null | grep -q "PROTSHELL" \
    && { echo "P2 FAIL: CONFIG.SYS still readable (the DEL never landed)"; RC=1; }
[ $RC -eq 0 ] && echo "p2 debugfs: HELLO.TXT intact, the deleted copies are gone"

if [ $HRC -eq 0 ] && [ $RC -eq 0 ]; then
    echo
    echo "RESULT: PASS (harness + both oracles)"
    exit 0
else
    echo
    echo "RESULT: FAIL"
    exit 1
fi
