#!/bin/bash
# Collects the Raspberry Pi 3 boot files in <build>/sdcard_files: the
# firmware (cloned once into $RPI_FIRMWARE, default /tmp/rpi-firmware),
# bootloader/config.txt and kernel8.img. Copy them to the root of a
# FAT32 SD card.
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

[ -d "$FW" ] || git clone --depth=1 https://github.com/raspberrypi/firmware "$FW"

cp "$FW/boot/bootcode.bin" "$FW/boot/start.elf" "$FW/boot/fixup.dat" "$OUT/"
cp "$SRC_DIR/bootloader/config.txt" "$OUT/"
cp "$BUILD_DIR/kernel8.img" "$OUT/"

cat > "$OUT/README.txt" << 'TXT'
Copy these files to the root of a FAT32 SD card.

The console is the PL011 UART at 115200 baud on the GPIO header:
  pin 6  GND
  pin 8  GPIO14 (TXD) -> the cable's RX
  pin 10 GPIO15 (RXD) -> the cable's TX
TXT

ls -lh "$OUT"
