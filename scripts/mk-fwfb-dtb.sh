#!/bin/bash
# scripts/mk-fwfb-dtb.sh - makes the firmware-framebuffer DTB: the
# machine's own device tree (QEMU dumps it with the exact boot shape),
# plus a framebuffer node - the stand-in for what a UEFI stub installs
# before the kernel runs (EDK2's QemuFdtSimplefbDxe adds the same node
# on real UEFI boots, under /chosen). boot.S parks the DTB pointer;
# fb_init finds the node and adopts the buffer instead of programming
# a device.
#
# The buffer sits at 0x5f000000: QEMU virt RAM, below the kernel's
# user window (mmu.h: MMU_USER_BASE 0x60000000, unmapped in the kernel's
# own tables) and outside the frame pool - 8 MB of room for a
# 1280x800 x8r8g8b8 framebuffer.
#
# Usage: scripts/mk-fwfb-dtb.sh <out.dtb>   (needs dtc: apt install
# device-tree-compiler)

set -euo pipefail

OUT="${1:?usage: mk-fwfb-dtb.sh <out.dtb>}"
command -v dtc >/dev/null 2>&1 || {
    echo "dtc not found (Debian: apt install device-tree-compiler)" >&2; exit 1; }
command -v python3 >/dev/null 2>&1 || { echo "python3 not found" >&2; exit 1; }

STEP=
TMP="$(mktemp -d)"
trap 'rc=$?; rm -rf "$TMP"; if [ $rc -ne 0 ]; then printf "::error::mk-fwfb-dtb failed (step: %s, rc %s)\n" "${STEP:-?}" "$rc"; fi' EXIT

STEP="dumpdtb"
echo "==> dumping the machine's own DTB"
qemu-system-aarch64 -machine virt,gic-version=3,dumpdtb="$TMP/base.dtb" \
    -cpu cortex-a72 -m 1G -smp 2 -display none

STEP="decompile"
echo "==> decompiling"
dtc -I dtb -O dts -o "$TMP/base.dts" "$TMP/base.dtb"

STEP="patch"
echo "==> adding the framebuffer node"
python3 - "$TMP/base.dts" "$TMP/fb.dts" <<'PY'
import re
import sys

src, dst = sys.argv[1], sys.argv[2]
text = open(src).read()

# dtc's decompiled indentation (one tab under the root) is what we
# expect, but nothing downstream cares: match it however it comes, and
# fall back to a direct child of the root - the parser matches any node
# with the right properties, the /chosen placement just follows the
# UEFI stub convention.
chosen = re.search(r'\n(\t+)chosen\s*\{', text)
if chosen:
    # The node goes at the END of /chosen's body: dts properties must
    # precede subnodes, and /chosen has its own (stdout-path...).
    # Brace-match to its closing brace; the dump has no strings with
    # braces in them (dtc would have quoted them anyway).
    depth, i = 1, chosen.end()
    while depth and i < len(text):
        if text[i] == '{':
            depth += 1
        elif text[i] == '}':
            depth -= 1
        i += 1
    if depth:
        sys.exit('unbalanced braces around /chosen in the dumped DTB')
    pad = chosen.group(1) + '\t'
    lines = pad + 'framebuffer@5f000000 {\n'
    body = ['compatible = "simple-framebuffer";',
            'reg = <0x0 0x5f000000 0x0 0x800000>;',
            'width = <1280>;',
            'height = <800>;',
            'stride = <5120>;',
            'format = "x8r8g8b8";']
    lines += ''.join(pad + '\t' + b + '\n' for b in body)
    lines += pad + '};'
    close = text.rfind('\n', 0, i - 1)   # start of /chosen's closing line
    text = text[:close] + '\n' + lines + text[close:]
else:
    root_end = re.search(r'\n\};\s*$', text)
    if not root_end:
        sys.exit('no /chosen node and no root closing brace in the dumped DTB')
    lines = '\tframebuffer@5f000000 {\n'
    body = ['compatible = "simple-framebuffer";',
            'reg = <0x0 0x5f000000 0x0 0x800000>;',
            'width = <1280>;',
            'height = <800>;',
            'stride = <5120>;',
            'format = "x8r8g8b8";']
    lines += ''.join('\t\t' + b + '\n' for b in body)
    lines += '\t};\n'
    pos = root_end.start()
    text = text[:pos] + '\n' + lines + text[pos:]

open(dst, 'w').write(text)
PY

STEP="compile"
echo "==> compiling"
if ! dtc -I dts -O dtb -o "$OUT" "$TMP/fb.dts" 2> "$TMP/dtc.err"; then
    sed -n '1,10p' "$TMP/dtc.err" | sed 's/^/  | /'
    sed -n '1,5p' "$TMP/dtc.err" | while IFS= read -r line; do
        printf '::error::dtc: %s\n' "$(printf '%s' "$line" | cut -c1-200)"
    done
    exit 1
fi

trap - EXIT
echo "wrote $OUT (1280x800 x8r8g8b8 at 0x60000000)"
