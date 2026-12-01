#!/usr/bin/env bash
# Boots the QEMU RISC-V kernel (os2warp-qemu-riscv.img) in
# qemu-system-riscv64 (virt, OpenSBI) with the mksdcard.py test card and
# asserts over the serial line: the banner, the card mounted (FAT boot
# partition as C:, ext4 as \mmc0p2), then DIR/TYPE reading real files
# from both volumes and the write commands (COPY/DEL/REN/MD/RD through
# the OS/2 API) exercising both filesystems. Afterwards it kills QEMU
# (SIGTERM flushes the card's backing file) and verifies the image from
# the host, the way boot-rpi.sh does; failures dump the serial tail as
# check annotations.
#
# Usage: boot-riscv.sh <build-dir>
set -uo pipefail

BUILD_DIR="${1:?build dir}"
KERNEL="$BUILD_DIR/os2warp-qemu-riscv.img"
CARD="$BUILD_DIR/sdcard.img"
[ -f "$KERNEL" ] || { echo "::error::$KERNEL missing - build the QEMU_RISCV kernel"; exit 1; }
[ -f "$CARD" ] || { echo "::error::$CARD missing - run: cmake --build $BUILD_DIR --target mksdcard"; exit 1; }

LOG="$(mktemp)"
FIFO="$(mktemp -u)"
mkfifo "$FIFO"
QPID=""

fail() {
    echo "::error::boot-riscv failed: $1"
    cp "$LOG" "$BUILD_DIR/serial-fail.log" 2>/dev/null

    if [ -s "$LOG" ]; then
        grep -aE "PANIC|Bad command|not found|No card|not mounted" "$LOG" \
            | tail -2 | tac \
            | while IFS= read -r line; do printf '::error::hit| %.240s\n' "$line"; done
        tail -6 "$LOG" | tac \
            | while IFS= read -r line; do printf '::error::serial| %.240s\n' "$line"; done
    else
        echo "::error::serial log is EMPTY - the kernel produced no output at all"
    fi
    rm -f "$FIFO" "$LOG"; kill "$QPID" 2>/dev/null; wait 2>/dev/null; exit 1
}

wait_log() {
    local pattern="$1" t="${2:-15}" n=0
    until grep -aqE "$pattern" "$LOG"; do
        sleep 0.5
        n=$((n + 1))
        if [ "$n" -ge $((t * 2)) ]; then
            echo "(wait_log timeout: $pattern)"
            return 1
        fi
    done
    return 0
}

# Cumulative-log-proof wait: match PATTERN only after the LAST line
# containing ANCHOR (the command just echoed) - a bare grep would also
# match the response of an earlier, similar command, and a whole round
# of green checks once passed that way without seeing their own failure.
wait_log_after() {
    local anchor="$1" pattern="$2" t="${3:-15}" n=0 start
    until grep -aqF "$anchor" "$LOG"; do
        sleep 0.5
        n=$((n + 1))
        if [ "$n" -ge $((t * 2)) ]; then
            echo "(no anchor: $anchor)"
            return 1
        fi
    done
    start=$(grep -anF "$anchor" "$LOG" | tail -1 | cut -d: -f1)
    n=0
    while ! tail -n +"$start" "$LOG" | grep -aqE "$pattern"; do
        sleep 0.5
        n=$((n + 1))
        if [ "$n" -ge $((t * 2)) ]; then
            echo "(wait_after timeout: $pattern)"
            return 1
        fi
    done
    return 0
}

send() { printf '%s\r' "$1" >&9; }

# Same recipe as the run target in CMakeLists.txt: OpenSBI (-bios default)
# enters the kernel at DDR + 0x200000; the card rides the PCI sdhci.
qemu-system-riscv64 --version | head -1
qemu-system-riscv64 -machine virt -smp 4 -m 512M -bios default \
    -kernel "$KERNEL" -device sdhci-pci \
    -drive if=none,id=os2sd,file="$CARD",format=raw \
    -device sd-card,drive=os2sd \
    -nographic -serial mon:stdio <"$FIFO" >"$LOG" 2>&1 &
QPID=$!

exec 9>"$FIFO"
trap 'kill "$QPID" 2>/dev/null; rm -f "$FIFO" "$LOG"' EXIT

wait_log "Type HELP" 90 || fail "no shell prompt (banner/prompt missing)"
wait_log "mounted at / \(C:\)" 20 || fail "boot FAT partition not mounted as C:"
wait_log "mmc0p2 mounted" 20 || fail "ext4 partition not mounted"

send "DIR"
wait_log "CONFIG\\.SYS" 15 || fail "DIR did not list CONFIG.SYS"

send "TYPE CONFIG.SYS"
wait_log "PROTSHELL=C:" 15 || fail "TYPE CONFIG.SYS did not show its content"

send "TYPE DOCS\\NOTE.TXT"
wait_log "subdirectory" 15 || fail "TYPE did not read the FAT subdirectory file"

send "DIR \\mmc0p2"
wait_log "HELLO\\.TXT" 15 || fail "DIR did not list the ext4 partition"

send "TYPE \\mmc0p2\\HELLO.TXT"
wait_log "ext4" 15 || fail "TYPE did not read the ext4 file"

# The write side (COPY/DEL/REN/MD/RD through the OS/2 API): copy inside
# C:, rename, delete, make and remove a directory, copy across to ext4
# (the FAT read feeding the ext4 write). One kept file per volume proves
# persistence host-side below; everything else is deleted again and must
# be gone from the image.
send "COPY CONFIG.SYS KEPT.SYS"
wait_log_after "COPY CONFIG.SYS KEPT.SYS" "1 file\(s\) copied" 30 \
    || fail "COPY on the FAT volume failed"

send "TYPE KEPT.SYS"
wait_log_after "TYPE KEPT.SYS" "PROTSHELL=C:" 15 \
    || fail "the copy differs from the original"

send "COPY CONFIG.SYS TMP.TXT"
wait_log_after "COPY CONFIG.SYS TMP.TXT" "1 file\(s\) copied" 30 \
    || fail "COPY (second) failed"

send "REN TMP.TXT TMP2.TXT"
send "TYPE TMP2.TXT"
wait_log_after "TYPE TMP2.TXT" "PROTSHELL=C:" 15 \
    || fail "REN did not move the content"

send "DEL TMP2.TXT"
send "TYPE TMP2.TXT"
wait_log_after "TYPE TMP2.TXT" "SYS0002" 15 \
    || fail "DEL did not remove the file"

send "MD WORK"
send "DIR"
wait_log_after "DIR" "<DIR>  WORK" 15 \
    || fail "DIR does not show the new directory"

send "RD WORK"

send "COPY README.TXT \\mmc0p2\\KEPT.TXT"
wait_log_after "COPY README.TXT \\mmc0p2\\KEPT.TXT" "1 file\(s\) copied" 30 \
    || fail "cross-volume COPY onto ext4 failed"

send "TYPE \\mmc0p2\\KEPT.TXT"
wait_log_after "TYPE \\mmc0p2\\KEPT.TXT" "QEMU RISC-V test card" 15 \
    || fail "ext4 readback of the copy failed"

send "COPY README.TXT \\mmc0p2\\COPIED.TXT"
wait_log_after "COPY README.TXT \\mmc0p2\\COPIED.TXT" "1 file\(s\) copied" 30 \
    || fail "cross-volume COPY (second) failed"

send "DEL \\mmc0p2\\COPIED.TXT"
send "TYPE \\mmc0p2\\COPIED.TXT"
wait_log_after "TYPE \\mmc0p2\\COPIED.TXT" "SYS0002" 15 \
    || fail "DEL on ext4 did not remove the file"

send "MD \\mmc0p2\\DOCS2"
send "RD \\mmc0p2\\DOCS2"

# REN keeps its file (the one write command whose persistence was only
# ever checked in-session): the old name must vanish, the content must
# not. On ext4, via a file copied purely to be renamed - while its FAT
# source README.TXT still exists ...
send "COPY README.TXT \\mmc0p2\\REN.TXT"
wait_log_after "COPY README.TXT \\mmc0p2\\REN.TXT" "1 file\(s\) copied" 30 \
    || fail "COPY for the ext4 rename failed"
send "REN \\mmc0p2\\REN.TXT \\mmc0p2\\RENAMED.TXT"
send "TYPE \\mmc0p2\\RENAMED.TXT"
wait_log_after "TYPE \\mmc0p2\\RENAMED.TXT" "QEMU RISC-V test card" 15 \
    || fail "the ext4 rename lost the content"
send "TYPE \\mmc0p2\\REN.TXT"
wait_log_after "TYPE \\mmc0p2\\REN.TXT" "SYS0002" 15 \
    || fail "the old name still resolves after REN"

# ... and on the FAT, renamed last, when nothing else needs it anymore.
send "REN README.TXT RENAMED.TXT"
send "TYPE RENAMED.TXT"
wait_log_after "TYPE RENAMED.TXT" "QEMU RISC-V test card" 15 \
    || fail "the FAT rename lost the content"

send "ECHO WRITES-DONE"
wait_log_after "ECHO WRITES-DONE" "WRITES-DONE" 15 \
    || fail "the shell never reached the end of the writes"

# Anything panic-shaped that arrived at any point is a failure even if a
# later wait matched.
if grep -aqE "PANIC|Bad command or file name" "$LOG"; then
    fail "serial log contains PANIC/Bad command"
fi

# The console said written/deleted - now the image has to agree. Kill
# QEMU (SIGTERM flushes the card's backing file) and verify from the
# host: KEPT.SYS/KEPT.TXT present with the right content (persistence),
# TMP/TMP2/COPIED.TXT/WORK/DOCS2 gone (the deletions). Writes that only
# reached the serial log fail here.
kill "$QPID" 2>/dev/null
wait "$QPID" 2>/dev/null

ORIG="$(mktemp)"
python3 - "$CARD" "$ORIG" <<'PY' || fail "the FAT on the image does not match what the shell did"
import struct, sys
img = open(sys.argv[1], 'rb').read()
base = struct.unpack_from('<I', img, 446 + 8)[0] * 512
b = img[base:base+512]
spc = b[13]
rsv = struct.unpack_from('<H', b, 14)[0]
nfats = b[16]
fat_off = base + rsv * 512
fat_sz = struct.unpack_from('<I', b, 36)[0]
def chain(clus):
    out = []
    while True:
        out.append(clus)
        nxt = struct.unpack_from('<I', img, fat_off + clus*4)[0] & 0x0FFFFFFF
        if nxt >= 0x0FFFFFF8: return out
        clus = nxt
def data(first):
    return b''.join(img[base + (rsv + nfats*fat_sz + (c-2)*spc)*512:
                       base + (rsv + nfats*fat_sz + (c-1)*spc)*512] for c in chain(first))
raw = data(struct.unpack_from('<I', b, 44)[0])
files = {}
for i in range(0, len(raw), 32):
    e = raw[i:i+32]
    if e[0] == 0: break
    if e[0] == 0xE5 or e[11] & 0x08: continue
    name = (e[0:8].decode(errors='replace').rstrip() + '.' +
            e[8:11].decode(errors='replace').rstrip()).rstrip('.').upper()
    clus = (struct.unpack_from('<H', e, 20)[0] << 16) | struct.unpack_from('<H', e, 26)[0]
    files[name] = data(clus)[:struct.unpack_from('<I', e, 28)[0]]
assert 'KEPT.SYS' in files, 'the kept copy never reached the FAT'
assert files['KEPT.SYS'] == files['CONFIG.SYS'], 'KEPT.SYS differs from CONFIG.SYS'
assert 'TMP.TXT' not in files and 'TMP2.TXT' not in files, 'DEL/REN never reached the FAT'
assert 'WORK' not in files, 'RD never reached the FAT'
assert 'RENAMED.TXT' in files and b'QEMU RISC-V test card' in files['RENAMED.TXT'], \
    'the FAT rename never landed (or its content is wrong)'
assert 'README.TXT' not in files, 'the old README.TXT name still exists in the FAT'
print('host-side FAT check: KEPT.SYS present and identical, deletions landed')
PY
if command -v debugfs >/dev/null; then
    P2="$(python3 -c "
import struct, sys
img = open(sys.argv[1], 'rb').read(512)
print(struct.unpack_from('<I', img, 446 + 16 + 8)[0] * 512,
      struct.unpack_from('<I', img, 446 + 16 + 12)[0] * 512)" "$CARD")"
    dd if="$CARD" of="$ORIG.p2" bs=512 \
        skip=$(($(echo $P2 | cut -d' ' -f1) / 512)) \
        count=$(($(echo $P2 | cut -d' ' -f2) / 512)) 2>/dev/null
    debugfs -R "cat /KEPT.TXT" "$ORIG.p2" 2>/dev/null | grep -q "QEMU RISC-V test card" \
        || fail "the kept copy never reached ext4 (or its content is wrong)"
    # debugfs exits 0 even when a command fails, so test content, not
    # status: an unlinked file cats to nothing, a freed directory stats
    # to nothing - while its raw dirent may still linger with inode 0.
    debugfs -R "cat /COPIED.TXT" "$ORIG.p2" 2>/dev/null | grep -q "QEMU RISC-V test card" \
        && fail "DEL never reached the ext4 image (COPIED.TXT still readable)"
    debugfs -R "stat /DOCS2" "$ORIG.p2" 2>/dev/null | grep -q "Inode:" \
        && fail "RD never reached the ext4 image (DOCS2 still resolvable)"
    if ! debugfs -R "cat /RENAMED.TXT" "$ORIG.p2" 2>/dev/null | grep -q "QEMU RISC-V test card"; then
        # Forensics: the root inode (size, i_block[]) tells whether the
        # dir inserts went to a block debugfs is not looking at.
        debugfs -R "stat <2>" "$ORIG.p2" 2>/dev/null | grep -aE "Size:|Type:|Links:|BLOCKS" | head -6 \
            | while IFS= read -r line; do printf '::error::ino2| %.200s\n' "$line"; done
        debugfs -R "ls -l /" "$ORIG.p2" 2>/dev/null | head -4 \
            | while IFS= read -r line; do printf '::error::ext4| %.200s\n' "$line"; done
        fail "the ext4 rename never landed (or its content is wrong)"
    fi
    debugfs -R "cat /REN.TXT" "$ORIG.p2" 2>/dev/null | grep -q "QEMU RISC-V test card" \
        && fail "REN never reached the ext4 image (REN.TXT still readable)"
    echo "host-side ext4 check: KEPT.TXT present with the right content, deletions landed"
    rm -f "$ORIG.p2"
fi
rm -f "$ORIG"

echo "boot-riscv: PASS - mounts, reads, the write path (copies, deletes, renames, directories), and the image itself all verified"
exit 0
