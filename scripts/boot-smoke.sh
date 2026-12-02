#!/bin/bash
# scripts/boot-smoke.sh - boots the QEMU kernel headless and checks the
# serial console: the banner, a command's reply, and - with a virtio-gpu
# attached - the GUI's framebuffer init (fb_init, the HiDPI metrics, the
# compositor) on the real boot path. This is the lighter cousin of
# run-vm.sh --test: no EL2, no guest program, just "the kernel comes up
# and its display stack initializes" - plus, when the GPT test disk has
# been built into the build dir, a real C: to run the shell's file
# commands and program-by-name dispatch against.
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
#        adopted buffer is the only display there is; el2 - boot with
#        virtualization=on and run VM TEST: the hypervisor boots its
#        built-in guest (PL011 MMIO, PSCI over hvc, timer preemption,
#        UART echo) - the same expectations as run-vm.sh --test.

set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${1:-$ROOT/build}"
MODE="${2:-virtio}"
KERNEL="$BUILD/os2warp.img"
[ -f "$KERNEL" ] || { echo "$KERNEL missing - build it (ci/scripts/build-qemu.sh)" >&2; exit 1; }
command -v qemu-system-aarch64 >/dev/null 2>&1 || {
    echo "qemu-system-aarch64 not found (Debian: apt install qemu-system-arm)" >&2; exit 1; }

# The GPT test disk (cmake --build <dir> --target mktestdisk), when it
# has been built: attached as virtio-blk disk0, it gives the boot a real
# C: (CONFIG.SYS and all) and the shell probes below something to run.
DISK="$BUILD/testdisk.img"
DISK_ARGS=()
if [ -f "$DISK" ]; then
    DISK_ARGS=(-drive "if=none,id=cdisk,file=$DISK,format=raw" -device virtio-blk-device,drive=cdisk)
fi

DTB=
case "$MODE" in
    fwfb|fwfb-nogpu)
        DTB="$BUILD/firmware-fb.dtb"
        [ -f "$DTB" ] || { echo "$DTB missing - make it (scripts/mk-fwfb-dtb.sh)" >&2; exit 1; } ;;
    virtio|el2) ;;
    *) echo "unknown mode: $MODE (virtio|fwfb|fwfb-nogpu|el2)" >&2; exit 1 ;;
esac

# fwfb-nogpu and el2 run without a virtio-gpu (the guest test needs no
# display). el2 needs the guest RAM carve-out at 0x80000000 to fit: 2G.
# (The ${var@+"$var"} expansion keeps bash 3.2 happy about empty arrays
# under set -u.)
GPU_OPT=(-device virtio-gpu-device)
[ "$MODE" = fwfb-nogpu ] || [ "$MODE" = el2 ] && GPU_OPT=()
MACHINE="virt,gic-version=3"
MEM=1G
[ "$MODE" = el2 ] && { MACHINE="virt,gic-version=3,virtualization=on"; MEM=2G; }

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
            printf '::error::QEMU exited while waiting for: %s\n' "$1"
            console_error
            return 1
        fi
        i=$(( i + 1 ))
        if [ "$i" -ge "$limit" ]; then
            echo "FAIL: timed out after $2s waiting for: $1" >&2
            printf '::error::timed out after %ss waiting for: %s\n' "$2" "$1"
            console_error
            return 1
        fi
        sleep 0.2
    done
}

console_error() {
    tail -80 "$LOG" | sed 's/^/  | /'
    # Newest first: GitHub keeps only the first annotations sent, and
    # serves them reversed - emitting oldest-first showed the boot's
    # early lines and hid whatever the failure looked like.
    tail -80 "$LOG" | grep -a . | tac | head -40 | while IFS= read -r line; do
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
    -machine "$MACHINE" -cpu cortex-a72 -accel tcg \
    -m "$MEM" -smp 2 \
    -kernel "$KERNEL" \
    ${DTB:+-dtb "$DTB"} \
    -global virtio-mmio.force-legacy=false \
    ${DISK_ARGS[@]+"${DISK_ARGS[@]}"} \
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

if [ "$MODE" = el2 ]; then
    # The hypervisor: status, then the built-in guest. The guest's
    # echo/prompt strings and the final exits summary are what
    # run-vm.sh --test has asserted for a long time.
    printf 'VM STATUS\r' >&3
    wait_for "Hypervisor: ready (EL2, stage-2 translation" 60 || fail

    printf 'VM TEST\r' >&3
    wait_for "type something" 120 || fail
    printf 'hello vm\r' >&3
    wait_for "hello vm" 60 || fail
    printf '\004' >&3
    wait_for "[VM] exits:" 60 || fail

    # The fault-attribution guest: it names the store's IPA and the
    # faulting instruction's PC, the host's stop line must repeat both.
    printf 'VM FAULT\r' >&3
    wait_for "fault will be at PC" 60 || fail
    wait_for "access to unmapped address" 60 || fail

    # The FP variant: the guest's SIMD store reaches the ISV-less data
    # abort (no syndrome decode - guest FP works since the world switch
    # switches vector registers), so the hypervisor must refuse it as
    # an internal error (ESR + PC, EC 0x25: data abort from the guest's
    # own EL) instead of decoding garbage.
    printf 'VM FAULT FP\r' >&3
    wait_for "fp fault will be at PC" 60 || fail
    wait_for "unhandled trap, ESR_EL2=0x" 60 || fail

    # The vector-integrity guest: fill v0..v31 + FPCR/FPSR with a
    # pattern, run through host preemptions (each a full world switch),
    # verify every value - the save/restore is checked for content.
    printf 'VM VEC\r' >&3
    wait_for "Vector check: 32/32" 120 || fail
    # The guest takes ~1s more (WFI phase + poweroff), so the DISPLAY
    # command must wait until the guest is gone: typed too soon it
    # lands in the guest's UART FIFO (dropped, the guest never reads)
    # and the shell never sees it.
    wait_for "[VM] vector guest done" 60 || fail

    # The GPR half of what VM VEC does for the vector half: the guest
    # fills x0..x30 and stores to a doorbell IPA; the host dumps the
    # saved context instead of stopping it, steps the PC, and the
    # guest verifies everything - SP included - came back.
    printf 'VM REGS\r' >&3
    wait_for "guest registers at the doorbell exit" 60 || fail
    wait_for "GPR check: 31/31" 60 || fail
    wait_for "[VM] regs guest done" 60 || fail

    # The EL1 system-register half: same doorbell shape - fill twelve
    # writable-but-inert EL1 sysregs, exit, the host dumps the saved
    # bank, the guest verifies everything came back.
    printf 'VM SYS\r' >&3
    wait_for "guest system registers at the doorbell exit" 60 || fail
    wait_for "Sysreg check: 12/12" 60 || fail
    wait_for "[VM] sys guest done" 60 || fail

    # Steady state: 100 doorbell round trips with everything verified
    # each round - the switch must not degrade across repeated cycles
    # (context slots reused, the MMIO-completion machinery cycling,
    # state leaking from the previous round - x0/x1 carry the round
    # number, so round 2 catches a leak).
    printf 'VM SOAK\r' >&3
    wait_for "Soak: 100/100" 120 || fail
    wait_for "[VM] soak guest done" 60 || fail

    # The other high-volume exit: the preemption path. The guest spins
    # through 40 vtimer ticks - every exit is the host's slice expiring
    # plus the vGIC injecting the guest's timer line - and its silent
    # IRQ handler must preserve the register pattern across all of
    # them; the guest verifies the pattern, the tick count and sp at
    # the end.
    printf 'VM PREEMPT\r' >&3
    wait_for "Preempt soak: 40/40" 120 || fail
    wait_for "[VM] preempt guest done" 60 || fail

    # No display device and no handoff on this boot: the report says so.
    printf 'DISPLAY\r' >&3
    wait_for "Display: none" 60 || fail
else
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

    printf 'DISPLAY\r' >&3
    if [ "$MODE" = virtio ]; then
        wait_for "Display: virtio-gpu device" 60 || fail
    else
        wait_for "Display: firmware handoff (adopted)" 60 || fail
    fi
fi

if [ "$MODE" = el2 ]; then
    # The whole guest, in order: EL2 came up, the guest ran at its own
    # EL1, PSCI works over hvc, the host preempts the guest (tick 3
    # spins with no traps - only host preemption injects that timer
    # interrupt), WFI wakeups work, UART RX interrupts echo, and the
    # guest powers off through PSCI SYSTEM_OFF.
    check "[HYP]    EL2 hypervisor : ready"
    check "Hypervisor: ready (EL2, stage-2 translation"
    check "Hello from the guest!"
    check "Guest is running at EL1"
    check "PSCI_VERSION over hvc: 1.0"
    check "tick 3"
    check "tick 6"
    check "hello vm"
    check "guest powered off via PSCI"
    check "unmapped address 0x00000000DEAD0000"
    check "unhandled trap, ESR_EL2=0x"
    check "(EC 0x24)"
    check "Vector check: 32/32 registers, FPCR, FPSR intact"
    check_not "MISMATCH"
    check "[VM] vector guest done"
    check "  x1 = 0x0000000000000001"
    check "  x20 = 0x00000000D00D0000"
    check "  x30 = 0x000000000000001E"
    check "  sp = 0x0000000040200000"
    check "GPR check: 31/31 registers intact"
    check "[VM] regs guest done"
    check "  tpidr_el1 = 0x5359000000000001"
    check "  tpidr_el0 = 0x5359000000000002"
    check "  tpidrro_el0 = 0x5359000000000003"
    check "  cntkctl_el1 = 0x5359000000000004"
    check "  par_el1 = 0x5359000000000005"
    check "  mdscr_el1 = 0x5359000000000006"
    check "  sp_el0 = 0x5359000000000007"
    check "  elr_el1 = 0x5359000000000008"
    check "  far_el1 = 0x5359000000000009"
    check "  contextidr_el1 = 0x000000005359000A"
    check "  spsr_el1 = 0x00000000000003C5"
    check "  esr_el1 = 0x000000005359000C"
    check "Sysreg check: 12/12 registers intact"
    check "[VM] sys guest done"
    check "Soak: 100/100 doorbell round trips intact"
    check "[VM] soak guest done"
    check "Preempt soak: 40/40 ticks, registers intact"
    check "[VM] preempt guest done"
    check "Display: none (no display device)"
    check "Mode: 1024x768 @ 32 bpp, scale x1 (DPI: 96 DPI fallback)"

    # Attribution, exactly: the PCs the guests announced must be the
    # PCs the host reported (the IPAs are already asserted by string).
    # The anchors are anchored on the message starts so the data
    # guest's line cannot match the fp guest's ("  fp fault ..." has a
    # different prefix).
    expected=$(grep -a "^  fault will be at PC" "$LOG" | tail -1 | sed 's/.*PC 0x\([0-9A-F]*\).*/\1/')
    reported=$(grep -a "access to unmapped address" "$LOG" | tail -1 | sed 's/.*at guest PC 0x\([0-9A-F]*\).*/\1/')
    if [ -n "$expected" ] && [ "$expected" = "$reported" ]; then
        echo "  ok   fault PC attributed exactly ($expected)"
    else
        echo "  FAIL fault PC: guest announced '$expected', host reported '$reported'"; STATUS=1
        printf '::error::fault PC mismatch: guest announced %s, host reported %s\n' "$expected" "$reported"
    fi
    fp_expected=$(grep -a "fp fault will be at PC" "$LOG" | tail -1 | sed 's/.*PC 0x\([0-9A-F]*\).*/\1/')
    fp_reported=$(grep -a "unhandled trap" "$LOG" | tail -1 | sed 's/.*at guest PC 0x\([0-9A-F]*\).*/\1/')
    if [ -n "$fp_expected" ] && [ "$fp_expected" = "$fp_reported" ]; then
        echo "  ok   fp fault PC attributed exactly ($fp_expected)"
    else
        echo "  FAIL fp fault PC: guest announced '$fp_expected', host reported '$fp_reported'"; STATUS=1
        printf '::error::fp fault PC mismatch: guest announced %s, host reported %s\n' "$fp_expected" "$fp_reported"
    fi
    # The regs guest: the pc the host dumped at the doorbell exit (the
    # un-stepped store) must be the store's own announced address.
    # Anchored forms: the sys guest's lines start "  sys doorbell ..."
    # and "  doorbell pc", which must not match these greps.
    regs_expected=$(grep -a "^  doorbell will be at PC" "$LOG" | tail -1 | sed 's/.*PC 0x\([0-9A-F]*\).*/\1/')
    regs_reported=$(grep -a "^  pc = 0x" "$LOG" | tail -1 | sed 's/.*pc = 0x\([0-9A-F]*\).*/\1/')
    if [ -n "$regs_expected" ] && [ "$regs_expected" = "$regs_reported" ]; then
        echo "  ok   doorbell PC attributed exactly ($regs_expected)"
    else
        echo "  FAIL doorbell PC: guest announced '$regs_expected', host dumped '$regs_reported'"; STATUS=1
        printf '::error::doorbell PC mismatch: guest announced %s, host dumped %s\n' "$regs_expected" "$regs_reported"
    fi
    sys_expected=$(grep -a "^  sys doorbell will be at PC" "$LOG" | tail -1 | sed 's/.*PC 0x\([0-9A-F]*\).*/\1/')
    sys_reported=$(grep -a "^  doorbell pc = 0x" "$LOG" | tail -1 | sed 's/.*pc = 0x\([0-9A-F]*\).*/\1/')
    if [ -n "$sys_expected" ] && [ "$sys_expected" = "$sys_reported" ]; then
        echo "  ok   sys doorbell PC attributed exactly ($sys_expected)"
    else
        echo "  FAIL sys doorbell PC: guest announced '$sys_expected', host dumped '$sys_reported'"; STATUS=1
        printf '::error::sys doorbell PC mismatch: guest announced %s, host dumped %s\n' "$sys_expected" "$sys_reported"
    fi
elif [ "$MODE" = fwfb ] || [ "$MODE" = fwfb-nogpu ]; then
    # The firmware handoff: the node's mode was found, the buffer
    # was adopted, and the device was left alone (the firmware
    # owns the scanout). An adopted display is a real display, so
    # the desktop auto-start gate passes.
    check "[FB] Framebuffer initialized"
    check "[FB] HiDPI"
    check "[WL] Compositor ready"
    check "Display this help"
    check "[FB] firmware framebuffer from DT: 1280x800"
    check "[FB] adopting firmware framebuffer"
    check "Starting the desktop"
    check "Display: firmware handoff (adopted)"
    check "Mode: 1280x800 @ 32 bpp, scale x1 (DPI: 96 DPI fallback)"
    check "Firmware handoff node: 1280x800 stride 5120 (adopted)"
    check_not "[GPU] virtio-gpu 2D scanout ready"
    [ "$MODE" = fwfb ] || check_not "[GPU] virtio-gpu control queue ready"
else
    check "[FB] Framebuffer initialized"
    check "[FB] HiDPI"
    check "[WL] Compositor ready"
    check "Display this help"
    # The virtio-gpu device on CI's QEMU advertises EDID; if the
    # capture stops working again, the HiDPI metrics silently drop
    # to the 96 DPI fallback - so this one is worth a hard check.
    check "[GPU] EDID captured"
    check "Display: virtio-gpu device"
    check "Mode: 1280x800 @ 32 bpp, scale x1 (DPI: EDID)"
fi

# Programs run by name, the way CMD.EXE does: the current directory
# first, then the SET PATH= directories, then /usr/bin under the
# UNIXROOT drive. With the test disk attached, C: is real: KAYTEVM.EXE
# goes into usr\bin (created here if the boot-time unixroot tree didn't
# make it: D:, its default drive, resolves to nothing on this disk) the
# way `rpm -i` fills the directory - and then BINHELLO is typed: the
# shell must find it there and RUN it. KAYTEVM has no bytecode file at
# that name, so it runs, prints its own complaint and exits non-zero -
# both lines prove the run; no "Bad command" proves the search. An
# unknown name must still report as it did. Without a disk there is
# nothing to run at all.
if [ -f "$DISK" ]; then
    printf 'MD usr\r' >&3
    printf 'MD usr\\bin\r' >&3
    printf 'COPY KAYTEVM.EXE usr\\bin\\BINHELLO.EXE\r' >&3
    wait_for "1 file(s) copied" 120 || fail
    printf 'BINHELLO\r' >&3
    wait_for "could not open" 120 || fail
    wait_for "returned 0x" 60 || fail
    check_not "Bad command or file name: BINHELLO"
    printf 'NOSUCHCMD\r' >&3
    wait_for "Bad command or file name: NOSUCHCMD" 60 || fail
    # BASIC.EXE - the interpreter as an OS/2 LX program - runs from the
    # console's RUN with the console as its terminal (the same image the
    # desktop's BASIC window and a Command Prompt's `basic` run): enter
    # a line in direct mode, quit, and the shell must take over again
    # (RUN's process exits 0 quietly, so the next command's output is
    # the proof it did).
    printf 'RUN \\BASIC.EXE\r' >&3
    wait_for "OS/2 Warp BASIC" 120 || fail
    printf 'PRINT "BASIC-AS-A-PROCESS"\r' >&3
    wait_for "BASIC-AS-A-PROCESS" 120 || fail
    printf 'QUIT\r' >&3
    printf 'ECHO BACK-FROM-BASIC\r' >&3
    wait_for "BACK-FROM-BASIC" 60 || fail
    check_not "?Syntax error"
else
    printf 'NOSUCHCMD\r' >&3
    wait_for "Bad command or file name: NOSUCHCMD" 60 || fail
fi

kill "$QEMU_PID" 2>/dev/null || true
QEMU_PID=

echo
[ "$STATUS" = 0 ] && { echo "PASS"; exit 0; }
fail
