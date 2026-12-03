#!/bin/bash
# Build the kernel and boot it in QEMU with EL2, so the
# built-in hypervisor (kernel/src/hyp.c, VM command) is usable.
#
# The kernel only gets EL2 when QEMU emulates it (-machine
# virt,virtualization=on), which means TCG: HVF can't hand a guest EL2 on
# Apple M1/M2. cortex-a72 keeps EL2 plain ARMv8.0 (no VHE). Guest RAM is
# carved from host RAM at 0x80000000, so -m must stay at 2G or more.
#
# Usage: scripts/run-vm.sh [options]
#   --no-build   don't (re)build, just run what's in build/
#   --no-disk    skip the BOOT/C: test disk (shell works, DIR etc. don't)
#   --test       non-interactive: run VM TEST, type into the guest, check
#                the output, exit 0/1 (log kept in build/run-vm-test.log)
#   --gdb        wait for a debugger on :1234
#   --usb        add an xHCI controller + USB keyboard (drivers/usb/xhci.c)
#   --fwfb       the firmware handoff instead of a device: a DTB with a
#                simple-framebuffer node (scripts/mk-fwfb-dtb.sh makes it
#                into build/) and no virtio-gpu - the kernel adopts the
#                stub's buffer as the display, the real UEFI-boot shape.
#                The desktop auto-starts on it; not with --wayland
#   --wayland    a display window (virtio-gpu), USB keyboard + tablet, and a
#                USB stick (HPFS, build/userland/stick.img, (re)made by
#                userland/make-stick.sh when the programs change) with the
#                desktop programs. At the prompt, DESKTOP [layout] starts the
#                desktop (it mounts the stick at \h): OS/2 Command Prompt
#                windows (Alt+Shift+Enter), Alt+P for programs, Alt+Shift+Q
#                back. For development: MOUNT usb0p1 \h, then
#                RUNELF \h\busybox sh                 (a shell on the console)
#                RUNELF \h\cage /h/wlclient           (Esc ends it)
#                The serial console isn't in this terminal then: it goes
#                to build/serial.log. Close the window (or Shut Down on
#                the desktop) to quit.
#   --serial     with --wayland: keep the serial console in this terminal
#                (the boot log, the [C:\]> prompt, Ctrl-A X quits QEMU)
#   --hvf        run natively with Apple's Hypervisor.framework (-accel hvf
#                -cpu host) instead of TCG: much faster, but no EL2 for the
#                kernel's own hypervisor (VM TEST; not with --test)
#   --smp N      N CPUs (default 4, or $SMP): programs' threads run on all
#                of them (kernel/src/smp.c)
#   -h, --help
#
# --wayland: the display starts at 1920x1080 (RES=WIDTHxHEIGHT for another
# size, up to 2560x1600) and follows the window when it's resized.
#
# Every run has a network card (virtio-net, QEMU's user networking: the
# guest is 10.0.2.15 by DHCP, the host 10.0.2.2, DNS 10.0.2.3): PING,
# IFCONFIG, HOST at the prompt. NET_FWD=",hostfwd=tcp::8080-:80" in the
# environment forwards host ports to the guest.
#
# Interactive: type VM TEST at the [C:\]> prompt. Inside the guest,
# Ctrl-D powers it off and Ctrl-] stops it from the host side. Ctrl-A X
# quits QEMU.

set -e

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/build"
BUILD_IT=1
USE_DISK=1
TEST_MODE=0
GDB_OPT=()
USB_OPT=()
WAYLAND=0
FWFB=0
SERIAL=0
HVF=0

while [ $# -gt 0 ]; do
    case "$1" in
        --no-build) BUILD_IT=0 ;;
        --no-disk)  USE_DISK=0 ;;
        --test)     TEST_MODE=1 ;;
        --gdb)      GDB_OPT=(-s -S) ;;
        --usb)      USB_OPT=(-device qemu-xhci -device usb-kbd) ;;
        --fwfb)     FWFB=1 ;;
        --wayland)  WAYLAND=1 ;;
        --serial)   SERIAL=1 ;;
        --hvf)      HVF=1 ;;
        --smp)      SMP="$2"; shift ;;
        -h|--help)  sed -n '2,41p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "Unknown option: $1 (see --help)" >&2; exit 1 ;;
    esac
    shift
done

command -v qemu-system-aarch64 >/dev/null 2>&1 || {
    echo "qemu-system-aarch64 not found (macOS: brew install qemu)" >&2; exit 1; }

# Build
if [ "$BUILD_IT" = 1 ]; then
    if [ ! -f "$BUILD/CMakeCache.txt" ]; then
        # A fresh configure picks AppleClang on macOS, which can't build a
        # freestanding aarch64 kernel - point it at LLVM clang explicitly.
        CC_ARGS=()
        if command -v brew >/dev/null 2>&1 && [ -x "$(brew --prefix llvm 2>/dev/null)/bin/clang" ]; then
            LLVM="$(brew --prefix llvm)/bin/clang"
            CC_ARGS=(-DCMAKE_C_COMPILER="$LLVM" -DCMAKE_ASM_COMPILER="$LLVM")
        fi
        cmake -S "$ROOT" -B "$BUILD" "${CC_ARGS[@]}"
    fi
    cmake --build "$BUILD" --target os2warp.img -j8
    if [ "$USE_DISK" = 1 ] && ! cmake --build "$BUILD" --target mktestdisk; then
        echo "warning: test disk build failed - booting without it" >&2
        USE_DISK=0
    fi
fi

KERNEL="$BUILD/os2warp.img"
[ -f "$KERNEL" ] || { echo "$KERNEL missing - run without --no-build" >&2; exit 1; }

# The firmware handoff: a DTB whose simple-framebuffer node stands in
# for the UEFI stub's (mk-fwfb-dtb.sh dumps QEMU's own tree and patches
# it). No virtio-gpu is attached in this mode, so the adopted buffer is
# the only display - what a real UEFI boot looks like to the kernel.
FWFB_OPT=()
if [ "$FWFB" = 1 ]; then
    [ "$WAYLAND" = 0 ] || { echo "--fwfb and --wayland are two different displays; pick one" >&2; exit 1; }
    command -v dtc >/dev/null 2>&1 || {
        echo "--fwfb needs dtc (Debian: apt install device-tree-compiler)" >&2; exit 1; }
    DTB="$BUILD/firmware-fb.dtb"
    "$ROOT/scripts/mk-fwfb-dtb.sh" "$DTB" >/dev/null
    FWFB_OPT=(-dtb "$DTB")
fi
DISK_OPT=()
if [ "$USE_DISK" = 1 ] && [ -f "$BUILD/testdisk.img" ]; then
    DISK_OPT=(-drive "if=none,id=cdisk,file=$BUILD/testdisk.img,format=raw" -device virtio-blk-device,drive=cdisk)   # (C:: a real disk - its writes kept)
fi

DISPLAY_OPT=(-display none -nographic)
SERIAL_OPT=(-serial mon:stdio)
if [ "$WAYLAND" = 1 ]; then
    STICK="$BUILD/userland/stick.img"
    if [ ! -f "$STICK" ] || [ -n "$(find "$BUILD/userland/bin" "$BUILD/userland/tests" \
                                    "$ROOT/userland/rootfs" -maxdepth 1 \
                                    -type f -newer "$STICK" 2>/dev/null | head -1)" ]; then
        [ -x "$BUILD/userland/bin/cage" ] || {
            echo "build the userland first: userland/build-libs.sh, build-compositor.sh, build-busybox.sh" >&2; exit 1; }
        "$ROOT/userland/make-stick.sh" "$STICK"
    fi
    USB_OPT=(-device qemu-xhci -device usb-kbd -device usb-tablet
             -device usb-storage,drive=stick -drive "if=none,id=stick,file=$STICK,format=raw")
    # HD to start with (RES=1600x900 for another size), and a window that
    # can be resized: the desktop follows it (zoom-to-fit: QEMU's cocoa
    # window is only resizable so; elsewhere QEMU ignores the option)
    RES="${RES:-1920x1080}"
    DISP=default
    [ "$(uname)" = Darwin ] && DISP="cocoa,zoom-to-fit=on"
    DISPLAY_OPT=(-global virtio-mmio.force-legacy=false
                 -device "virtio-gpu-device,xres=${RES%x*},yres=${RES#*x}" -display "$DISP")
    # Only the window: the kernel's console goes to a file. With no input
    # on it, desktop_at_boot() can't be stopped, so the desktop always starts.
    [ "$SERIAL" = 1 ] || SERIAL_OPT=(-serial "file:$BUILD/serial.log")
fi

if [ "$HVF" = 1 ]; then
    [ "$TEST_MODE" = 0 ] || { echo "--test needs EL2 (TCG); drop --hvf" >&2; exit 1; }
    ACCEL=(-machine virt,gic-version=3 -cpu host -accel hvf)
else
    ACCEL=(-machine virt,gic-version=3,virtualization=on -cpu cortex-a72 -accel tcg)
fi

QEMU=(qemu-system-aarch64
      "${ACCEL[@]}"
      -m 2G
      -smp "${SMP:-4}"
      -kernel "$KERNEL"
      "${FWFB_OPT[@]}"
      "${DISK_OPT[@]}"
      "${SERIAL_OPT[@]}"
      -global virtio-mmio.force-legacy=false
      -device virtio-net-device,netdev=lan0 -netdev "user,id=lan0${NET_FWD:-}"
      "${DISPLAY_OPT[@]}"
      "${USB_OPT[@]}"
      "${GDB_OPT[@]}")

if [ "$TEST_MODE" = 0 ]; then
    if [ "$WAYLAND" = 1 ] && [ "$SERIAL" = 0 ]; then
        echo "Booting into the desktop (console log: $BUILD/serial.log). Close the window to quit."
    elif [ "$HVF" = 1 ]; then
        echo "Booting natively (HVF, no EL2: no VM TEST).  Ctrl-A X quits QEMU."
    else
        echo "Booting with EL2 (TCG). At the prompt: VM TEST.  Ctrl-A X quits QEMU."
    fi
    exec "${QEMU[@]}"
fi

# --test: drive the console through a FIFO and check what comes back
LOG="$BUILD/run-vm-test.log"
TMP="$(mktemp -d)"
QEMU_PID=
cleanup() {
    exec 3>&- 2>/dev/null || true
    [ -n "$QEMU_PID" ] && kill "$QEMU_PID" 2>/dev/null || true
    rm -rf "$TMP"
}
trap cleanup EXIT

mkfifo "$TMP/in"
: > "$LOG"
"${QEMU[@]}" < "$TMP/in" > "$LOG" 2>&1 &
QEMU_PID=$!
exec 3> "$TMP/in"

# wait_for <fixed string> <seconds>
wait_for() {
    local i=0 limit=$(( $2 * 5 ))
    while ! grep -qF -- "$1" "$LOG"; do
        if ! kill -0 "$QEMU_PID" 2>/dev/null; then
            echo "FAIL: QEMU exited while waiting for: $1" >&2; return 1
        fi
        i=$(( i + 1 ))
        if [ "$i" -ge "$limit" ]; then
            echo "FAIL: timed out after $2s waiting for: $1" >&2; return 1
        fi
        sleep 0.2
    done
}

fail() { echo; echo "---- last 40 lines of $LOG ----"; tail -40 "$LOG"; exit 1; }

echo "Booting (TCG)..."
wait_for "Type HELP for the commands" 120 || fail
sleep 1
printf 'VM TEST\r' >&3
wait_for "type something" 60 || fail
printf 'hello vm\r' >&3
wait_for "hello vm" 20 || fail
printf '\004' >&3
wait_for "[VM] exits:" 20 || fail

STATUS=0
check() {
    if grep -qF -- "$1" "$LOG"; then
        echo "  ok   $1"
    else
        echo "  FAIL $1"; STATUS=1
    fi
}
echo "Checking guest output:"
check "[HYP]    EL2 hypervisor : ready"
check "Hello from the guest!"
check "Guest is running at EL1"
check "PSCI_VERSION over hvc: 1.0"
check "tick 3"          # reached only through host preemption
check "tick 6"          # WFI wakeups by the timer
check "hello vm"        # UART RX interrupt -> echo
check "guest powered off via PSCI"
echo
sed -n '/\[VM\] exits:/p' "$LOG"
[ "$STATUS" = 0 ] && echo "PASS" || { echo "FAIL (log: $LOG)"; fail; }
