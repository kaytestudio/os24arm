#!/bin/bash
# tests/run-host-tests.sh - runs every test suite that works on the build
# machine, in one command. A suite whose toolchain is missing is skipped
# with the reason instead of failing, so this is safe on a fresh machine:
# whatever can run, runs, and the summary says what didn't. Exit status:
# nonzero when a run suite failed.
#
# The kernel-side tests (VM TEST, the RUNELF programs) need the QEMU run;
# tests/README.md indexes those.
#
# Usage: tests/run-host-tests.sh [suite ...]
#   no arguments: every suite (display ext4 f2fs os2x86 os2x86-arm64 a64)

set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

have() { command -v "$1" >/dev/null 2>&1; }

cc_ok()    { have clang || have cc || have gcc; }
# The ext4, f2fs and os2x86 suites compile with clang: on PATH as clang,
# or $CC when it names a versioned one (CI's clang-17).
clang_ok() {
    if have clang; then return 0; fi
    case "${CC:-}" in
        clang*) command -v "$CC" >/dev/null 2>&1 ;;
        *) return 1 ;;
    esac
}
e2fsprogs_ok() {
    have mkfs.ext4 ||
    [ -x /sbin/mke2fs ] || [ -x /usr/sbin/mke2fs ] ||
    [ -x /opt/homebrew/opt/e2fsprogs/sbin/mkfs.ext4 ] ||
    [ -x /usr/local/opt/e2fsprogs/sbin/mkfs.ext4 ]
}
llvm_tools_ok() {
    local L V
    L="$(brew --prefix llvm 2>/dev/null || echo /usr)/bin"
    [ -x "$L/llvm-objdump" ] && [ -x "$L/llvm-mc" ] && return 0
    # Debian/Ubuntu's version-suffixed names (test_a64.sh picks the same).
    V="${LLVM_VERSION:-17}"
    [ -x "/usr/bin/llvm-objdump-$V" ] && [ -x "/usr/bin/llvm-mc-$V" ]
}

PASS=0 FAIL=0 SKIP=0
FAILED=""

# Exit 2 = the suite skipped itself and printed the reason (the
# os2x86-arm64 suite builds anyway and only skips its qemu run).
run_suite() {
    local name="$1" skip="$2" rc; shift 2
    echo
    echo "=== $name ==="
    if [ -n "$skip" ]; then
        echo "SKIP: $skip"
        SKIP=$((SKIP + 1))
    elif "$@"; then
        PASS=$((PASS + 1))
    else
        rc=$?
        if [ $rc -eq 2 ]; then
            SKIP=$((SKIP + 1))
        else
            FAIL=$((FAIL + 1))
            FAILED="$FAILED $name"
            echo "FAILED: $name"
        fi
    fi
}

ALL="display ext4 fat vfs hpfs f2fs os2x86 os2x86-arm64 a64"
WANT="$*"
[ $# -eq 0 ] && WANT="$ALL"

suite_wanted() {
    local w
    for w in $WANT; do
        [ "$w" = "$1" ] && return 0
    done
    return 1
}

if suite_wanted display; then
    R=""
    cc_ok || R="no C compiler (clang, cc or gcc)"
    run_suite "display: HiDPI display driver unit tests" "$R" \
        scripts/test_display_driver.sh
fi

if suite_wanted ext4; then
    R=""
    cc_ok || R="no C compiler (clang, cc or gcc)"
    [ -z "$R" ] && { e2fsprogs_ok || R="e2fsprogs (mkfs.ext4) not found"; }
    run_suite "ext4: driver against mke2fs and e2fsck" "$R" \
        scripts/test_ext4_driver.sh
fi

if suite_wanted fat; then
    R=""
    cc_ok || R="no C compiler (clang, cc or gcc)"
    [ -z "$R" ] && { have python3 || R="python3 not found"; }
    run_suite "fat: FAT16+FAT32 write path through the VFS and the OS/2 API" "$R" \
        scripts/test_fat_driver.sh
fi

if suite_wanted vfs; then
    R=""
    cc_ok || R="no C compiler (clang, cc or gcc)"
    [ -z "$R" ] && { have python3 || R="python3 not found"; }
    [ -z "$R" ] && { e2fsprogs_ok || R="e2fsprogs (mke2fs) not found"; }
    run_suite "vfs: mounts, the current directory and cross-volume COPY" "$R" \
        scripts/test_vfs_driver.sh
fi

if suite_wanted hpfs; then
    R=""
    cc_ok || R="no C compiler (clang, cc or gcc)"
    [ -z "$R" ] && { have python3 || R="python3 not found"; }
    run_suite "hpfs: OS/2's HPFS write path through the VFS and the OS/2 API" "$R" \
        scripts/test_hpfs_driver.sh
fi

if suite_wanted f2fs; then
    R=""
    cc_ok || R="no C compiler (clang, cc or gcc)"
    run_suite "f2fs: driver self-consistency" "$R" \
        scripts/test_f2fs_driver.sh
fi

if suite_wanted os2x86; then
    R=""
    cc_ok || R="no C compiler"
    [ -z "$R" ] && { clang_ok || R="no clang (PATH or \$CC; cross-compiles the i386 test program)"; }
    [ -z "$R" ] && { have python3 || R="python3 not found"; }
    run_suite "os2x86: emulator test program" "$R" \
        userland/os2x86/test/run-tests.sh
fi

if suite_wanted os2x86-arm64; then
    # The suite builds the aarch64 emulator unconditionally and skips (rc 2)
    # only its qemu run when no qemu-aarch64 is installed.
    R=""
    have python3 || R="python3 not found"
    run_suite "os2x86-arm64: the emulator built for aarch64, run under qemu" "$R" \
        scripts/test_os2x86_arm64.sh
fi

if suite_wanted a64; then
    R=""
    cc_ok || R="no C compiler"
    [ -z "$R" ] && { llvm_tools_ok || R="LLVM tools (llvm-objdump, llvm-mc) not found"; }
    [ -z "$R" ] && { have python3 || R="python3 not found"; }
    run_suite "a64: DEBUG's U and A against LLVM" "$R" \
        dos/tests/test_a64.sh
fi

echo
echo "=== Host suites: $PASS passed, $FAIL failed, $SKIP skipped ==="
[ -n "$FAILED" ] && echo "failed:$FAILED"
[ $FAIL -eq 0 ]
