# CI

Builds the os24arm kernel images and an ISO holding the QEMU one, on both GitHub
Actions (`.github/workflows/build.yml`) and Jenkins (`Jenkinsfile` at the
repo root). Both run the scripts here:

Every GitHub Actions job also runs `tools/aidetect.py` over the tree - the
in-house audit for machine-generated-looking content (vocabulary, stub
markers, emoji, assistant trailers; see the file). Over the threshold the
build is red.

- `scripts/install-deps-linux.sh`: installs the pinned clang/lld/llvm,
  cmake, and xorriso on a Debian/Ubuntu runner.
- `scripts/build-qemu.sh [build-dir]`: configures and builds the
  QEMU-target kernel image (`os2warp.img`) and an ISO holding it
  (`os2warp-arm64.iso`, via CMake's `iso` target and `scripts/build_iso.sh`
  at the repo root). The ISO doesn't boot by itself: there's no EFI loader.
- `scripts/build-rpi.sh [build-dir]`: configures and builds the
  Raspberry Pi 3+ kernel image (`kernel8.img`). The CI job then runs the
  `sdcard` target, which packs `os2warp-rpi3.img` (flashable SD card
  image) alongside it.
- `scripts/boot-rpi.sh <kernel8.img> <os2warp-rpi3.img>`: boots the Pi
  kernel in QEMU's raspi3b with the packed card image and asserts over
  the serial line that the shell mounts the boot FAT partition as C: and
  the ext4 partition, then reads files from both, drives the write
  commands (COPY/DEL/MD/RD on both volumes) and - after QEMU exits -
  verifies on the host that the writes actually landed in the image
  (FAT walk + debugfs). Runs in the GitHub Actions rpi3 job; failures
  dump the serial tail as check annotations.
- `scripts/boot-riscv.sh <build-dir>`: boots the QEMU RISC-V kernel in
  qemu-system-riscv64 (virt, OpenSBI) with the mksdcard.py test card and
  asserts over the serial line that both volumes mount, DIR/TYPE read
  real files from FAT and ext4, and the write commands (COPY/DEL/REN/
  MD/RD through the OS/2 API) work on both; then kills QEMU and
  verifies the card image from the host (FAT walk + debugfs), the way
  boot-rpi.sh does. Runs in the GitHub Actions QEMU RISC-V job;
  failures dump the serial tail as check annotations.
- `scripts/build-beagle.sh <BBB|BEAGLEV_AHEAD|QEMU_RISCV> [build-dir]`:
  configures and builds the BeagleBone Black (`os2warp-bbb.img`) or
  BeagleV-Ahead (`os2warp-beaglev-ahead.img`) kernel image, plus the
  `uEnv.txt` that boots it from U-Boot, or the same RV64 kernel for QEMU's
  riscv64 virt machine (`os2warp-qemu-riscv.img`).

The build scripts take the clang binary from `CC` (default `clang`); on a
Debian/Ubuntu runner set it to the versioned name `install-deps-linux.sh`
installs, e.g. `clang-17`.

To build locally the same way CI does:

```sh
ci/scripts/build-qemu.sh build
ci/scripts/build-rpi.sh build-rpi
ci/scripts/build-beagle.sh BBB build-bbb
ci/scripts/build-beagle.sh BEAGLEV_AHEAD build-beaglev-ahead
ci/scripts/build-beagle.sh QEMU_RISCV build-qemu-riscv
```

Without `install-deps-linux.sh`, the prerequisites are the ones in
[docs/building.md](../docs/building.md).
