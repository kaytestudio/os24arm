#!/usr/bin/env bash
# Boots the Raspberry Pi 3 kernel8.img in QEMU (raspi3b) with the packed
# SD card image, types a few commands over the serial line and asserts the
# serial output: the prompt mounts the boot FAT partition as C: and the
# ext4 hard-disk partition as \mmc0p2, then DIR/TYPE read real files from
# both. This is the Pi port's boot smoke - the kernel's own PL011 code
# runs, not the QEMU virt PL011 the boot-smoke.sh job drives.
#
# Usage: boot-rpi.sh <kernel8.img> <sdcard.img>
set -uo pipefail

KERNEL="${1:?kernel8.img path}"
CARD="${2:?sd card image path}"

LOG="$(mktemp)"
FIFO="$(mktemp -u)"
mkfifo "$FIFO"

fail() {
    # GitHub keeps only the first ~10 check-run annotations per job and
    # serves them reversed; GitHub's own exit-code annotation is newest.
    # So: reason first, then the serial log's last lines as annotations -
    # newest first - and say so plainly when QEMU wrote nothing at all.
    echo "::error::boot-rpi failed: $1"
    if [ -s "$LOG" ]; then
        grep -aE "PANIC|Bad command|not found|No card" "$LOG" \
            | tail -2 | tac \
            | while IFS= read -r line; do printf '::error::hit| %.240s\n' "$line"; done
        tail -6 "$LOG" | tac \
            | while IFS= read -r line; do printf '::error::serial| %.240s\n' "$line"; done
    else
        echo "::error::serial log is EMPTY - the kernel produced no output at all"
    fi
    rm -f "$FIFO" "$LOG"; kill "$QPID" 2>/dev/null; wait 2>/dev/null; exit 1
}

# wait_log PATTERN TIMEOUT_S - poll the serial log for an extended grep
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

send() { printf '%s\r' "$1" >&9; }

qemu-system-aarch64 -M raspi3b -kernel "$KERNEL" -sd "$CARD" \
    -serial stdio -display none -no-reboot <"$FIFO" >"$LOG" 2>&1 &
QPID=$!

# Hold the write end open for the whole run; EOF mid-run could stop QEMU.
exec 9>"$FIFO"

trap 'kill "$QPID" 2>/dev/null; rm -f "$FIFO" "$LOG" "$ORIG" "$ORIG.p2"' EXIT

# The firmware normally runs first; -kernel boots straight away. The
# kernel itself is a few KB - but the SD identify can take a moment.
wait_log "Type HELP" 30 || fail "no shell prompt (banner/prompt missing)"
wait_log "mounted at / \(C:\)" 15 || fail "boot FAT partition not mounted as C:"

send "DIR"
wait_log "BOOTCODE\.BIN" 15 || fail "DIR did not list the boot partition"
wait_log "CONFIG\.TXT" 15 || fail "DIR did not list CONFIG.TXT"

send "TYPE CONFIG.TXT"
wait_log "arm_64bit=1" 15 || fail "TYPE CONFIG.TXT did not show config.txt content"

send "DIR \mmc0p2"
wait_log "mmc0p2 mounted" 15 || fail "ext4 hard-disk partition not mounted"
wait_log "read/write" 15 || fail "ext4 mounted read-only (mke2fs feature flags?)"
wait_log "HELLO\.TXT" 15 || fail "DIR did not list the ext4 partition"

send "TYPE \mmc0p2\HELLO.TXT"
wait_log "hard-disk partition" 15 || fail "TYPE did not read the ext4 file"

# The write path: copy, read back, delete - on both volumes - and a
# directory created and removed on ext4.
send "COPY CONFIG.TXT COPYTEST.TXT"
wait_log "bytes copied /CONFIG.TXT -> /COPYTEST.TXT" 15 \
    || fail "COPY onto C: (FAT) failed"
send "TYPE COPYTEST.TXT"
wait_log "arm_64bit=1" 15 || fail "FAT readback of the copy failed"
send "DEL COPYTEST.TXT"
wait_log "Deleted /COPYTEST.TXT" 15 || fail "DEL on C: (FAT) failed"

send "MD WORK"
wait_log "Directory created /WORK" 15 || fail "MD on C: (FAT) failed"
send "RD WORK"
wait_log "Deleted /WORK" 15 || fail "RD on C: (FAT) failed"

send "COPY CONFIG.TXT \mmc0p2\CONFIG.CPY"
wait_log "bytes copied /CONFIG.TXT -> /mmc0p2/CONFIG.CPY" 15 \
    || fail "COPY onto the ext4 partition failed"
send "TYPE \mmc0p2\CONFIG.CPY"
wait_log "arm_64bit=1" 15 || fail "ext4 readback of the copy failed"
send "DEL \mmc0p2\CONFIG.CPY"
wait_log "Deleted /mmc0p2/CONFIG.CPY" 15 || fail "DEL on ext4 failed"

send "MD \mmc0p2\DOCS2"
wait_log "Directory created /mmc0p2/DOCS2" 15 || fail "MD on ext4 failed"
send "RD \mmc0p2\DOCS2"
wait_log "Deleted /mmc0p2/DOCS2" 15 || fail "RD on ext4 failed"

# Files the host-side check can demand to SEE: a write that is later
# deleted proves nothing on its own (absent is also what never-written
# looks like). KEPT.TXT stays.
send "COPY CONFIG.TXT KEPT.TXT"
wait_log "bytes copied /CONFIG.TXT -> /KEPT.TXT" 15 \
    || fail "final COPY onto C: failed"
send "COPY CONFIG.TXT \mmc0p2\KEPT.TXT"
wait_log "bytes copied /CONFIG.TXT -> /mmc0p2/KEPT.TXT" 15 \
    || fail "final COPY onto ext4 failed"

# Anything panic-shaped that arrived at any point is a failure even if a
# later wait matched.
if grep -aqE "PANIC|Bad command or file name" "$LOG"; then
    fail "serial log contains PANIC/Bad command"
fi

# The console said written/deleted - now the image has to agree. Kill
# QEMU (SIGTERM flushes the card's backing file) and verify from the
# host: KEPT.TXT present with the right content on BOTH volumes (the
# write path's persistence), COPYTEST.TXT/CONFIG.CPY/WORK/DOCS2 gone
# (the deletions). Writes that only reached the serial log fail here.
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
open(sys.argv[2], 'wb').write(files['CONFIG.TXT'])
assert 'KEPT.TXT' in files, 'the kept copy never reached the FAT'
assert files['KEPT.TXT'] == files['CONFIG.TXT'], 'KEPT.TXT differs from CONFIG.TXT'
assert 'COPYTEST.TXT' not in files, 'DEL never reached the FAT'
assert 'WORK' not in files, 'RD never reached the FAT'
print('host-side FAT check: KEPT.TXT present and identical, deletions landed')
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
    debugfs -R "cat /KEPT.TXT" "$ORIG.p2" 2>/dev/null | grep -q "arm_64bit=1" \
        || fail "the kept copy never reached ext4 (or its content is wrong)"
    # debugfs exits 0 even when a command fails, so test content, not
    # status: an unlinked file cats to nothing, a freed directory stats
    # to nothing - while its raw dirent may still linger with inode 0.
    debugfs -R "cat /CONFIG.CPY" "$ORIG.p2" 2>/dev/null | grep -q "arm_64bit=1" \
        && fail "DEL never reached the ext4 image (CONFIG.CPY still readable)"
    debugfs -R "stat /DOCS2" "$ORIG.p2" 2>/dev/null | grep -q "Inode:" \
        && fail "RD never reached the ext4 image (DOCS2 still resolvable)"
    echo "host-side ext4 check: KEPT.TXT present with the right content, deletions landed"
    rm -f "$ORIG.p2"
fi

echo "boot-rpi: PASS - mounts, reads, the write path, and the image itself all verified"
exit 0
