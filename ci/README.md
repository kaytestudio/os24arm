# CI

Builds the os24arm kernel images and an ISO holding the QEMU one, on both GitHub
Actions (`.github/workflows/build.yml`) and Jenkins (`Jenkinsfile` at the
repo root). Both run the scripts here:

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
