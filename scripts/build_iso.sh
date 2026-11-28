#!/bin/bash

set -e

BUILD_DIR="$1"
ISO_BUILD_DIR="$BUILD_DIR/iso_build"
ISO_OUTPUT="$BUILD_DIR/os2warp-arm64.iso"

echo "Building ISO..."

rm -rf "$ISO_BUILD_DIR"
mkdir -p "$ISO_BUILD_DIR/OS2"

echo "  Copying kernel..."
cp "$BUILD_DIR/os2warp.img" "$ISO_BUILD_DIR/OS2/"

cat > "$ISO_BUILD_DIR/README.TXT" << 'EOF'
OS/2 Warp 4.52 for ARM64

/OS2/os2warp.img is the kernel image. The ISO has no EFI loader, so it
doesn't boot by itself: boot the image with QEMU's -kernel option.
EOF

echo "  Building ISO image..."
if command -v xorriso >/dev/null 2>&1; then
    xorriso -as mkisofs \
        -o "$ISO_OUTPUT" \
        -V "OS2WARP_ARM64" \
        -J -R \
        "$ISO_BUILD_DIR"
elif command -v mkisofs >/dev/null 2>&1; then
    mkisofs \
        -o "$ISO_OUTPUT" \
        -V "OS2WARP_ARM64" \
        -J -R \
        "$ISO_BUILD_DIR"
else
    echo "Error: No ISO creation tool found"
    exit 1
fi

ls -lh "$ISO_OUTPUT"
