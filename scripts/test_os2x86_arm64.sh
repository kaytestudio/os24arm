#!/bin/bash
# scripts/test_os2x86_arm64.sh - runs the x86 emulator's OS2TEST suite with
# the emulator built for ARM64: aarch64-linux-musl, statically linked, the
# same shape the OS ships (userland/build-tests.sh), executed under QEMU's
# aarch64 user-mode emulator. The build machine's run-tests.sh exercises
# the emulator compiled for the build machine; this exercises the build
# the OS actually runs.
#
# Needs: python3 (elf2lx.py), zig (pip's ziglang works) for both the i386
# guest program (when clang is absent) and the aarch64 build, and
# qemu-aarch64 (-static). Without zig or qemu this reports SKIP and exits
# 2, so run-host-tests.sh can skip it with the reason.
#
# Usage: scripts/test_os2x86_arm64.sh

set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
T="$ROOT/userland/os2x86"
OUT="$ROOT/build/os2x86-test-arm64"
LLVM="$(brew --prefix llvm 2>/dev/null || echo /usr)/bin"
mkdir -p "$OUT"

# The guest program's compiler and the aarch64 builder both come from zig
# when clang is absent; zig itself is required either way for the aarch64
# build.
command -v python3 >/dev/null 2>&1 || { echo "SKIP: python3 not found"; exit 2; }

ZIG="python3 -m ziglang"
if ! $ZIG version >/dev/null 2>&1; then
    echo "SKIP: no zig (pip install ziglang builds the aarch64 emulator)"
    exit 2
fi

QEMU=""
for q in qemu-aarch64-static qemu-aarch64; do
    if command -v "$q" >/dev/null 2>&1; then QEMU="$q"; break; fi
done

echo "=== Building OS2TEST.EXE (i386) ==="
# The guest program: $CC or clang with --target=i386 (CI, the author's
# machine); zig cc -target x86-freestanding is the fallback (same clang
# frontend under the hood).
if [ -n "${CC:-}" ] && command -v "$CC" >/dev/null 2>&1; then
    "$CC" --target=i386-unknown-none-elf -march=pentiumpro -mno-sse -mno-mmx \
        -ffreestanding -fno-pic -fno-builtin -O1 -c "$T/test/os2test.c" -o "$OUT/os2test.o"
elif command -v clang >/dev/null 2>&1 || [ -x "$LLVM/clang" ]; then
    CL="$(command -v clang || echo "$LLVM/clang")"
    "$CL" --target=i386-unknown-none-elf -march=pentiumpro -mno-sse -mno-mmx \
        -ffreestanding -fno-pic -fno-builtin -O1 -c "$T/test/os2test.c" -o "$OUT/os2test.o"
else
    $ZIG cc -target x86-freestanding -mcpu=pentiumpro \
        -ffreestanding -fno-pic -fno-builtin -O1 -c "$T/test/os2test.c" -o "$OUT/os2test.o"
fi
python3 "$T/test/elf2lx.py" "$OUT/os2test.o" "$OUT/OS2TEST.EXE"

echo
echo "=== Building os2x86 for aarch64-linux-musl (zig cc) ==="
# Static, like the OS's musl build; -O2 -Wall as build-tests.sh uses.
# Built even without qemu: the build itself is worth testing on every push.
$ZIG cc -target aarch64-linux-musl -O2 -Wall \
    -o "$OUT/os2x86-aarch64" "$T/os2x86.c" "$T/cpu.c"
file "$OUT/os2x86-aarch64" 2>/dev/null || true

if [ -z "$QEMU" ]; then
    echo
    echo "SKIP: no qemu-aarch64 (apt install qemu-user-static runs the binary; the aarch64 build above passed)"
    exit 2
fi

echo
echo "=== OS2TEST.EXE under the aarch64 emulator ($QEMU) ==="
cd "$OUT"
set +e
OS2TEST=yes "$QEMU" ./os2x86-aarch64 OS2TEST.EXE one "two three" > os2test-arm64.out 2> os2test-arm64.err
st=$?
set -e
grep -E "^FAIL|passed|failed" os2test-arm64.out || true
if [ $st -ne 0 ] || grep -q "^FAIL" os2test-arm64.out || grep -q "some tests failed" os2test-arm64.out; then
    echo "os2x86 arm64: FAIL (emulator exit $st)"
    [ -s os2test-arm64.err ] && { echo "-- stderr --"; head -20 os2test-arm64.err; }
    exit 1
fi
echo "os2x86 arm64: ok"
