#!/bin/bash
# scripts/test_display_driver.sh - tests the HiDPI display driver on the
# build machine: compiles drivers/display with the host compiler and runs
# drivers/display/tests/host_harness.c, a unit test of the pure-C parts
# (HiDPI metrics and the 96 DPI fallback, EDID/CTA-861 parsing, the DDC
# bit-bang against a simulated open-drain bus with E-DDC segments, GOP
# and device-tree handoff, blitter clipping, fractional-scale seams,
# damage tracking, glyphs). The MMU item of the bring-up checklist needs
# a running AArch64 kernel, so it stays manual (docs/display-driver.md).
#
# Usage: scripts/test_display_driver.sh

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

# $CC first (CI pins clang-17), then whatever clang/cc/gcc is on PATH.
if [ -n "${CC:-}" ] && command -v "$CC" >/dev/null 2>&1; then
    CC_BIN="$(command -v "$CC")"
else
    CC_BIN="$(command -v clang || command -v cc || command -v gcc)"
fi
if [ -z "$CC_BIN" ]; then
    echo "no C compiler found (clang, cc or gcc)" >&2
    exit 1
fi
BIN="$WORK/display_harness"

echo "=== Compiling host_harness with the display driver ($CC_BIN) ==="
# -idirafter, not -I: kernel/include has freestanding stand-ins for libc
# headers (its stdint.h has no uint64_t) that must not shadow the system's;
# with -idirafter they only supply what the system lacks (types.h, ...).
# Same warning set the kernel build gives the library (-Wpedantic -Werror
# come from drivers/display/CMakeLists.txt), so drift breaks the test
# before it breaks the kernel build.
"$CC_BIN" -std=c11 -Wall -Wextra -Wpedantic -Werror -fno-builtin \
    -I "$ROOT/drivers/display" \
    -idirafter "$ROOT/kernel/include" \
    -o "$BIN" \
    "$ROOT/drivers/display/tests/host_harness.c" \
    "$ROOT/drivers/display/hidpi_display.c" \
    "$ROOT/drivers/display/edid.c" \
    "$ROOT/drivers/display/ddc_gpio.c" \
    "$ROOT/drivers/display/gop_hook.c" \
    "$ROOT/drivers/display/simplefb.c" \
    "$ROOT/drivers/display/fb_blit.c" \
    "$ROOT/drivers/display/fb_damage.c" \
    "$ROOT/drivers/display/fb_glyph.c"

echo
echo "=== Running the display driver tests ==="
"$BIN"
