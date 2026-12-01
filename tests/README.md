# Tests

`run-host-tests.sh` here runs every host-side suite in one command,
skipping (with the reason) the ones whose toolchain isn't installed.
CI runs the same command in its `host-tests` job
(.github/workflows/build.yml, clang-17 on ubuntu-24.04), so every suite
runs there on each push and pull request. docs/building.md's
Tests section covers the same ground from the build's point of view.

## Host suites

| Suite | Checks | Needs |
|---|---|---|
| `display` | drivers/display unit tests: HiDPI metrics and the 96 DPI fallback, EDID/CTA-861 parsing, the DDC bit-bang against a simulated open-drain bus, GOP and device-tree handoffs, blitter clipping, fractional-scale seams, damage tracking, glyphs | any C compiler |
| `ext4` | fs/ext4 read/write against an image made by mke2fs, then `e2fsck -f` as the independent oracle | clang, e2fsprogs |
| `fat` | kernel/src/fat32.c's FAT16 and FAT32 write path (COPY/REN/DEL/MD/RD) through the VFS and the OS/2 API, against images built by the repo's own mkfat_image.py and mksdcard.py, verified by a python FAT walk | cc, python3 |
| `vfs` | vfs.c's mount routing and os2_api.c's path resolution (DosResolvePath forms, CD, relative opens) over both filesystems at once, on a whole mksdcard.py card: FAT32 as /, ext4 as /mmc0p2; cross-volume COPY verified by a FAT walk + debugfs | cc, python3, e2fsprogs |
| `hpfs` | fs/hpfs - OS/2's High Performance File System - read/write (COPY/REN/DEL/MD/RD) through the VFS and the OS/2 API, against a volume built by the repo's own mkhpfs.py, verified by the repo's own hpfsck.py | cc, python3 |
| `f2fs` | fs/f2fs formats its own image, writes, remounts and re-reads (self-consistency; no fsck.f2fs oracle exists) | clang |
| `os2x86` | the x86 emulator runs OS2TEST.EXE; real OpenWatcom C, C++, DLL and PM programs when OpenWatcom is there | cc, clang, python3 |
| `os2x86-arm64` | the same suite with the emulator built for aarch64-linux-musl - the build the OS ships - executed under qemu-aarch64; the build leg runs wherever zig is, the run leg needs qemu | zig (`pip install ziglang`), qemu-aarch64 (`qemu-user-static`), python3 |
| `a64` | DEBUG's U and A against llvm-objdump/llvm-mc: the kernel's every instruction, FP/SIMD included, plus 150000 random encodings | cc, LLVM tools (versioned ones picked up via `LLVM_VERSION`), python3 |

Pick suites by name: `tests/run-host-tests.sh ext4 f2fs`.

## Kernel-side (needs QEMU)

- `scripts/run-vm.sh --test` boots the kernel and checks the hypervisor's `VM TEST` output.
- The userland tests (processes, threads, signals, IPC, ptys, /proc, demand paging, Wayland) build with `userland/build-tests.sh` onto the C: test disk and run with `RUNELF \h\name` at the console.
- The desktop, shell and DEBUG commands are exercised on the serial console and the GUI run targets (`make run`, `run-gui`, `run-vm`).

CI (`.github/workflows/build.yml`) builds the QEMU image and ISO on every push.
