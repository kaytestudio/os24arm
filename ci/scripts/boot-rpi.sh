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

console_error() {
    # GitHub keeps only the first ~10 check-run annotations per job and
    # serves them reversed - print newest first so the tail wins.
    grep -aE "PANIC|Bad command|MISMATCH|not found|No card|not mounted" \
        "$LOG" | tail -10 | tac \
        | while IFS= read -r line; do printf '::error::%.300s\n' "$line"; done
    echo "::error::boot-rpi failed: $1 (serial log:)"
    tail -30 "$LOG"
}

fail() { console_error "$1"; rm -f "$FIFO" "$LOG"; kill "$QPID" 2>/dev/null; wait 2>/dev/null; exit 1; }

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

trap 'kill "$QPID" 2>/dev/null; rm -f "$FIFO" "$LOG"' EXIT

# The firmware normally runs first; -kernel boots straight away. The
# kernel itself is a few KB - but the SD identify can take a moment.
wait_log "Type HELP" 30 || fail "no shell prompt (banner/prompt missing)"
wait_log "mounted at / \\(C:\\)" 15 || fail "boot FAT partition not mounted as C:"

send "DIR"
wait_log "BOOTCODE\\.BIN" 15 || fail "DIR did not list the boot partition"
wait_log "CONFIG\\.TXT" 15 || fail "DIR did not list CONFIG.TXT"

send "TYPE CONFIG.SYS"
wait_log "arm_64bit=1" 15 || fail "TYPE CONFIG.SYS did not show config.txt content"

send "DIR \\mmc0p2"
wait_log "mmc0p2 mounted" 15 || fail "ext4 hard-disk partition not mounted"
wait_log "HELLO\\.TXT" 15 || fail "DIR did not list the ext4 partition"

send "TYPE \\mmc0p2\\HELLO.TXT"
wait_log "hard-disk partition" 15 || fail "TYPE did not read the ext4 file"

# Anything panic-shaped that arrived at any point is a failure even if a
# later wait matched.
if grep -aqE "PANIC|Bad command or file name" "$LOG"; then
    fail "serial log contains PANIC/Bad command"
fi

echo "boot-rpi: PASS - prompt mounted C: (FAT boot) and \\mmc0p2 (ext4), DIR/TYPE verified on both"
exit 0
