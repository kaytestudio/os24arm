#!/bin/bash
# scripts/mk-fwfb-dtb.sh - makes the firmware-framebuffer DTB: the
# machine's own device tree (QEMU dumps it with the exact boot shape),
# plus a /chosen framebuffer node - the stand-in for what a UEFI stub
# installs before the kernel runs (EDK2's QemuFdtSimplefbDxe adds the
# same node on real UEFI boots). boot.S parks the DTB pointer;
# fb_init finds the node and adopts the buffer instead of programming
# a device.
#
# The buffer sits at 0x60000000: QEMU virt RAM, below the kernel's
# frame pool (mmu.h: MMU_POOL_BASE 0x64000000) and well above the
# kernel image - 8 MB of room for a 1280x800 x8r8g8b8 framebuffer.
#
# Usage: scripts/mk-fwfb-dtb.sh <out.dtb>   (needs dtc: apt install
# device-tree-compiler)

set -euo pipefail

OUT="${1:?usage: mk-fwfb-dtb.sh <out.dtb>}"
command -v dtc >/dev/null 2>&1 || {
    echo "dtc not found (Debian: apt install device-tree-compiler)" >&2; exit 1; }
command -v python3 >/dev/null 2>&1 || { echo "python3 not found" >&2; exit 1; }

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

# Dump the machine's own tree with the same shape boot-smoke boots.
qemu-system-aarch64 -machine virt,gic-version=3,dumpdtb="$TMP/base.dtb" \
    -cpu cortex-a72 -m 1G -smp 2 -display none
dtc -I dtb -O dts -o "$TMP/base.dts" "$TMP/base.dtb"

python3 - "$TMP/base.dts" "$TMP/fb.dts" <<'PY'
import sys

src, dst = sys.argv[1], sys.argv[2]
node = (
    '\t\tframebuffer@60000000 {\n'
    '\t\t\tcompatible = "simple-framebuffer";\n'
    '\t\t\treg = <0x0 0x60000000 0x0 0x800000>;\n'
    '\t\t\twidth = <1280>;\n'
    '\t\t\theight = <800>;\n'
    '\t\t\tstride = <5120>;\n'
    '\t\t\tformat = "x8r8g8b8";\n'
    '\t\t};\n'
)
text = open(src).read()
marker = '\tchosen {'
if marker not in text:
    sys.exit('no /chosen node in the dumped DTB')
text = text.replace(marker, marker + '\n' + node, 1)
open(dst, 'w').write(text)
PY

dtc -I dts -O dtb -o "$OUT" "$TMP/fb.dts"
echo "wrote $OUT (1280x800 x8r8g8b8 at 0x60000000 under /chosen)"
