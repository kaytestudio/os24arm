#!/usr/bin/env python3
"""Build the Raspberry Pi 3+ SD card image (cmake --build build-rpi --target sdcard).

Layout (MBR, 96 MB):
  p1  FAT32, active (boot) - what the Pi firmware loads: bootcode.bin,
      start.elf, fixup.dat, config.txt, kernel8.img, README.TXT. Everything
      in the --boot-dir must have an 8.3 name, like a card the firmware
      would read anyway.
  p2  ext4 (only with --mke2fs PATH) - the hard-disk partition, so the card
      ships with storage for the day the port has a driver to mount it.

The FAT32 volume is written directly by this script (8.3 names, no LFN),
so no mtools/mkfs.fat is needed; ext4 needs e2fsprogs 1.43+ (`mke2fs -d`).
Usage:

    mksdcard-rpi3.py [--mke2fs PATH] [--boot-dir DIR] OUTPUT.img
"""

import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mksdcard import FIRST_LBA, SECTOR, build_ext4, build_fat32

CARD_BYTES = 128 * 1024 * 1024      # power of two: QEMU's SD model requires it
FAT_BYTES = 40 * 1024 * 1024        # >= 65525 clusters at 512 B/cluster: FAT32

README = """OS/2 Warp 4.52 for ARM64 - Raspberry Pi 3+
==========================================

This is the flashable SD card image (p1: FAT32 boot, p2: ext4 data).

The console is the PL011 UART at 115200 baud on the GPIO header:
  pin 6  GND
  pin 8  GPIO14 (TXD) -> the cable's RX
  pin 10 GPIO15 (RXD) -> the cable's TX

The shell mounts the boot partition as C: and the ext4 partition as
\\mmc0p2. Try: DIR, TYPE CONFIG.SYS, DIR \\mmc0p2, TYPE \\mmc0p2\\HELLO.TXT.
"""


def name83_ok(name):
    base, _, ext = name.upper().partition('.')
    return base and len(base) <= 8 and len(ext) <= 3


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--mke2fs', help='mke2fs binary; adds an ext4 partition 2')
    ap.add_argument('--boot-dir', default='.',
                    help='directory with the boot files (default: .)')
    ap.add_argument('output')
    args = ap.parse_args()

    tree = {'README.TXT': README.replace('\n', '\r\n').encode()}
    for name in sorted(os.listdir(args.boot_dir)):
        path = os.path.join(args.boot_dir, name)
        if not os.path.isfile(path):
            continue
        if not name83_ok(name):
            raise SystemExit('%s: not an 8.3 name; rename it before packing'
                             % name)
        with open(path, 'rb') as f:
            tree[name.upper()] = f.read()
    if not name83_ok('kernel8.img') or 'KERNEL8.IMG' not in tree:
        raise SystemExit('kernel8.img missing from %s; build the RPI3 kernel '
                         'first' % args.boot_dir)

    fat = build_fat32(tree, FAT_BYTES // SECTOR)

    parts = [(0x0C, True, fat)]                      # FAT32 (LBA), active
    if args.mke2fs:
        parts.append((0x83, False, build_ext4(args.mke2fs, {
            'HELLO.TXT': b'The hard-disk partition. The serial prompt has no '
                         b'storage driver yet; this is where one will mount.\n',
            'docs/NOTE.TXT': b'ext4 is case-sensitive: this is docs\\NOTE.TXT.\n',
        })))

    card = bytearray(CARD_BYTES)
    mbr = bytearray(SECTOR)
    lba = FIRST_LBA
    for i, (ptype, active, blob) in enumerate(parts):
        sectors = len(blob) // SECTOR
        struct.pack_into('<B3sB3sII', mbr, 446 + 16 * i, 0x80 if active else 0,
                         b'\0\0\0', ptype, b'\0\0\0', lba, sectors)
        card[lba * SECTOR:lba * SECTOR + len(blob)] = blob
        lba += sectors
    assert lba * SECTOR <= CARD_BYTES
    mbr[510:512] = b'\x55\xAA'
    card[0:SECTOR] = mbr

    with open(args.output, 'wb') as f:
        f.write(card)
    names = ', '.join(n for n in tree if n != 'README.TXT')
    print('%s: %d MB card, FAT32 boot (%s)%s'
          % (args.output, CARD_BYTES >> 20, names,
             ' + ext4 hard disk' if args.mke2fs else ''))
    return 0


if __name__ == '__main__':
    sys.exit(main())
