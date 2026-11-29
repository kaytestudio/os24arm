#!/bin/bash
# scripts/boot-smoke.sh - boots the QEMU kernel headless and checks the
# serial console: the banner, a command's reply, and - with a virtio-gpu
# attached - the GUI's framebuffer init (fb_init, the HiDPI metrics, the
# compositor) on the real boot path. This is the lighter cousin of
# run-vm.sh --test: no EL2, no disk, no guest program, just "the kernel
# comes up and its display stack initializes".
#
# Usage: scripts/boot-smoke.sh [build-dir] [mode]     (default: build/,
# virtio - the image must exist; ci/scripts/build-qemu.sh makes it)
#
# Modes: virtio - the usual boot, the kernel programs a virtio-gpu
#        scanout; fwfb - boot with a DTB that carries a simple-
#        framebuffer node (scripts/mk-fwfb-dtb.sh), the stand-in for a
#        UEFI stub handoff: fb_init must adopt that buffer and leave
#        the device untouched; fwfb-nogpu - the same handoff with NO
#        virtio-gpu device at all, the real UEFI-boot shape: the
#        adopted buffer is the only display there is.

set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${1:-$ROOT/build}"
MODE="${2:-virtio}"
KERNEL="$BUILD/os2warp.img"
[ -f "$KERNEL" ] || { echo "$KERNEL missing - build it (ci/scripts/build-qemu.sh)" >&2; exit 1; }
command -v qemu-system-aarch64 >/dev/null 2>&1 || {
    echo "qemu-system-aarch64 not found (Debian: apt install qemu-system-arm)" >&2; exit 1; }

DTB=
case "$MODE" in
    fwfb|fwfb-nogpu)
        DTB="$BUILD/firmware-fb.dtb"
        [ -f "$DTB" ] || { echo "$DTB missing - make it (scripts/mk-fwfb-dtb.sh)" >&2; exit 1; } ;;
    virtio) ;;
    *) echo "unknown mode: $MODE (virtio|fwfb|fwfb-nogpu)" >&2; exit 1 ;;
esac

# fwfb-nogpu: no virtio-gpu device at all - the adopted firmware buffer
# is the only display. (The ${var@+"$var"} expansion keeps bash 3.2
# happy about empty arrays under set -u.)
GPU_OPT=(-device virtio-gpu-device)
[ "$MODE" = fwfb-nogpu ] && GPU_OPT=()

TMP="$(mktemp -d)"
LOG="$TMP/console-$MODE.log"
QEMU_PID=
cleanup() {
    exec 3>&- 2>/dev/null || true
    [ -n "$QEMU_PID" ] && kill "$QEMU_PID" 2>/dev/null || true
    rm -rf "$TMP"
}
trap cleanup EXIT

# wait_for <fixed string> <seconds>. On failure, the console's last lines
# go to the step log AND to ::error:: annotations, which the checks API
# serves even when GitHub's log storage is having an outage.
wait_for() {
    local i=0 limit=$(( $2 * 5 ))
    while ! grep -qF -- "$1" "$LOG"; do
        if ! kill -0 "$QEMU_PID" 2>/dev/null; then
            echo "FAIL: QEMU exited while waiting for: $1" >&2
            console_error
            return 1
        fi
        i=$(( i + 1 ))
        if [ "$i" -ge "$limit" ]; then
            echo "FAIL: timed out after $2s waiting for: $1" >&2
            console_error
            return 1
        fi
        sleep 0.2
    done
}

console_error() {
    tail -15 "$LOG" | sed 's/^/  | /'
    tail -15 "$LOG" | grep -a . | head -12 | while IFS= read -r line; do
        printf '::error::console: %s\n' "$(printf '%s' "$line" | cut -c1-200)"
    done
}

STATUS=0
check() {
    if grep -qF -- "$1" "$LOG"; then
        echo "  ok   $1"
    else
        echo "  FAIL $1"; STATUS=1
        printf '::error::boot check failed (mode %s): %s\n' "$MODE" "$1"
    fi
}

# check_not <string>: it must NOT be in the console (the firmware-
# framebuffer boot leaves the device untouched, so its scanout line
# must be absent).
check_not() {
    if grep -qF -- "$1" "$LOG"; then
        echo "  FAIL unexpected: $1"; STATUS=1
        printf '::error::boot check failed (mode %s): unexpected %s\n' "$MODE" "$1"
    else
        echo "  ok (absent)   $1"
    fi
}
fail() {
    echo
    echo "---- last 40 lines of the console ----"
    tail -40 "$LOG"
    grep -aE '\[FB\]|\[GPU\]|\[WL\]' "$LOG" | head -14 | while IFS= read -r line; do
        printf '::error::display lines: %s\n' "$(printf '%s' "$line" | cut -c1-160)"
    done
    grep -a . "$LOG" | tail -12 | while IFS= read -r line; do
        printf '::error::console: %s\n' "$(printf '%s' "$line" | cut -c1-200)"
    done
    exit 1
}

echo "Booting (TCG, headless, $MODE mode)..."
mkfifo "$TMP/in"
: > "$LOG"
qemu-system-aarch64 \
    -machine virt,gic-version=3 -cpu cortex-a72 -accel tcg \
    -m 1G -smp 2 \
    -kernel "$KERNEL" \
    ${DTB:+-dtb "$DTB"} \
    -global virtio-mmio.force-legacy=false \
    ${GPU_OPT[@]+"${GPU_OPT[@]}"} \
    -display none \
    -serial mon:stdio \
    < "$TMP/in" > "$LOG" 2>&1 &
QEMU_PID=$!
exec 3> "$TMP/in"

wait_for "Type HELP for the commands" 240 || fail

# The banner prints BEFORE desktop_at_boot() opens its 5 s "press a key
# here to stay at the console" window, and that window eats serial input
# as its cancel key - a GUI typed too soon loses its first character
# (seen in CI: the shell received "UI"). Cancel the window explicitly,
# let the shell settle, then drive the commands.
sleep 2
printf '\r' >&3
sleep 1

gui_ok=0
for attempt in 1 2 3; do
    printf 'GUI\r' >&3
    if wait_for "[FB] Framebuffer initialized" 45; then
        gui_ok=1
        break
    fi
    echo "attempt $attempt: no framebuffer init from GUI; retrying" >&2
    sleep 2
done
[ "$gui_ok" = 1 ] || fail
wait_for "[FB] HiDPI" 120 || fail
wait_for "[WL] Compositor ready" 120 || fail

printf 'HELP\r' >&3
wait_for "Display this help" 60 || fail

check "[FB] Framebuffer initialized"
check "[FB] HiDPI"
check "[WL] Compositor ready"
check "Display this help"
case "$MODE" in
    fwfb|fwfb-nogpu)
        # The firmware handoff: the node's mode was found, the buffer
        # was adopted, and the device was left alone (the firmware
        # owns the scanout). An adopted display is a real display, so
        # the desktop auto-start gate passes.
        check "[FB] firmware framebuffer from DT: 1280x800"
        check "[FB] adopting firmware framebuffer"
        check "Starting the desktop"
        check_not "[GPU] virtio-gpu 2D scanout ready"
        [ "$MODE" = fwfb ] || check_not "[GPU] virtio-gpu control queue ready" ;;
    *)
        # The virtio-gpu device on CI's QEMU advertises EDID; if the
        # capture stops working again, the HiDPI metrics silently drop
        # to the 96 DPI fallback - so this one is worth a hard check.
        check "[GPU] EDID captured" ;;
esac

kill "$QEMU_PID" 2>/dev/null || true
QEMU_PID=

echo
[ "$STATUS" = 0 ] && { echo "PASS"; exit 0; }
fail
