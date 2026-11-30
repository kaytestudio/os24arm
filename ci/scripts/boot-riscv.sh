#!/usr/bin/env bash
# Boots the QEMU RISC-V kernel (os2warp-qemu-riscv.img) in
# qemu-system-riscv64 (virt, OpenSBI) with the mksdcard.py test card and
# asserts over the serial line: the banner, the card mounted (FAT boot
# partition as C:, ext4 as \mmc0p2), then DIR/TYPE reading real files
# from both volumes. The RISC-V shell has no write commands - this is
# the read-path boot smoke; the Pi's (boot-rpi.sh) covers the write
# path. Failures dump the serial tail as check annotations, the way
# boot-rpi.sh does.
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

send() { printf '%s\r' "$1" >&9; }

# Same recipe as the run target in CMakeLists.txt: OpenSBI (-bios default)
# enters the kernel at DDR + 0x200000; the card rides the PCI sdhci.
# No explicit -device sd-card: 8.2's virt auto-attaches an if=none drive
# to the machine's SD bus, and a second card would collide on the id
# ("Device with id 'sd0' already exists", as CI's first run showed).
qemu-system-riscv64 -machine virt -smp 4 -m 512M -bios default \
    -kernel "$KERNEL" -device sdhci-pci \
    -drive if=none,id=sd0,file="$CARD",format=raw \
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

if grep -aqE "PANIC|Bad command or file name" "$LOG"; then
    fail "serial log contains PANIC/Bad command"
fi

echo "boot-riscv: PASS - booted via OpenSBI, both volumes mounted, DIR/TYPE verified on FAT and ext4"
exit 0
