#!/bin/bash
# Collects the Raspberry Pi 3 boot files in <build>/sdcard_files and packs
# them into <build>/os2warp-rpi3.img, a flashable SD card image (MBR:
# FAT32 boot partition; ext4 hard-disk partition when mke2fs is available).
# Without the image, copy sdcard_files to the root of a FAT32 SD card.
#
# The firmware blobs come from $RPI_FIRMWARE if set (a firmware checkout or
# a directory with the files), else they are downloaded (~3 MB; a clone of
# the whole firmware repo is only the offline fallback).
#
# Usage: create_sdcard.sh <build-dir> <source-dir>

set -e

BUILD_DIR="$1"
SRC_DIR="$2"
OUT="$BUILD_DIR/sdcard_files"
FW="${RPI_FIRMWARE:-/tmp/rpi-firmware}"

if [ ! -f "$BUILD_DIR/kernel8.img" ]; then
    echo "kernel8.img not found; build the RPI3 kernel first" >&2
    exit 1
fi

rm -rf "$OUT"
mkdir -p "$OUT"

mkdir -p "$FW"
for f in bootcode.bin start.elf fixup.dat; do
    if [ ! -s "$FW/$f" ] && [ ! -s "$FW/boot/$f" ]; then
        curl -sfL "https://raw.githubusercontent.com/raspberrypi/firmware/master/boot/$f" \
            -o "$FW/$f" || {
            echo "curl failed; cloning raspberrypi/firmware into $FW" >&2
            [ -d "$FW/.git" ] || git clone --depth=1 \
                https://github.com/raspberrypi/firmware "$FW"
        }
    fi
    src="$FW/$f"
    [ -s "$src" ] || src="$FW/boot/$f"
    if [ ! -s "$src" ]; then
        echo "firmware file $f not found in $FW" >&2
        exit 1
    fi
    cp "$src" "$OUT/"
done

cp "$SRC_DIR/bootloader/config.txt" "$OUT/"
cp "$BUILD_DIR/kernel8.img" "$OUT/"

cat > "$OUT/README.txt" << 'TXT'
OS/2 Warp 4.52 for ARM64 - Raspberry Pi 3+

Either flash os2warp-rpi3.img (the whole card, FAT32 boot + ext4 data)
or copy these files to the root of a FAT32 SD card.

The console is the PL011 UART at 115200 baud on the GPIO header:
  pin 6  GND
  pin 8  GPIO14 (TXD) -> the cable's RX
  pin 10 GPIO15 (RXD) -> the cable's TX

The shell mounts the boot partition as C: and the ext4 partition as
\mmc0p2. Try: DIR, TYPE CONFIG.SYS, DIR \mmc0p2, TYPE \mmc0p2\HELLO.TXT.
TXT

MKE2FS="$(command -v mke2fs || true)"
python3 "$SRC_DIR/scripts/mksdcard-rpi3.py" \
    ${MKE2FS:+--mke2fs "$MKE2FS"} --boot-dir "$OUT" \
    "$BUILD_DIR/os2warp-rpi3.img"

ls -lh "$OUT" "$BUILD_DIR/os2warp-rpi3.img"
