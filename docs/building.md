# Building, running and testing

## `scripts/desktop.sh`

`scripts/desktop.sh` builds everything and boots QEMU into the desktop:

| step | script | |
|---|---|---|
| kernel, C: test disk | CMake | `build/os2warp.img` |
| musl sysroot | `userland/build-musl.sh` | |
| libraries (wayland, wlroots, pixman, xkbcommon, fcft, ...) | `userland/build-libs.sh` | |
| musl's `libc.so` / dynamic linker, the dynamic-linking test | `userland/build-dynamic.sh` | `build/userland/dyn` |
| busybox | `userland/build-busybox.sh` | |
| foot, fuzzel, cage, dwl | `userland/build-compositor.sh` | |
| packages: musl-devel, LLVM (libc++ for the shell) | `userland/build-rpms.sh` | an hour or more, the first time |
| the Workplace Shell | `userland/build-wps.sh` | |
| test programs, os2cmd, os2x86 | `userland/build-tests.sh` | always |
| the USB stick (HPFS) | `userland/make-stick.sh` | always |

Finished steps are skipped on the next run. The options:

| option | |
|---|---|
| `--hvf` | run natively with Apple's Hypervisor.framework: much faster (without it QEMU emulates the CPU) |
| `--rebuild` | every step again |
| `--all-packages` | build every package in `userland/rpm`, for `\OS2\RPMS` on the stick |
| `--os2-demos` | put the x86 OS/2 test programs (built with OpenWatcom) on the stick, in `\OS2DEMOS` |
| `--build-only` | build, don't boot |
| `--res WxH` | the display's starting size (1920x1080; the window can be resized, up to 2560x1600) |

## Prerequisites

The build machine is a Mac (Apple silicon or Intel) with Homebrew; Linux
works for the kernel alone.

```bash
# macOS
brew install llvm lld qemu cmake rpm meson ninja pkg-config bison gperf make
export PATH="$(brew --prefix llvm)/bin:$PATH"
clang --version        # must be LLVM's clang, not Apple's

# Ubuntu / Debian (the kernel)
sudo apt install clang lld llvm qemu-system-arm cmake
```

A fresh `cmake -B build` on macOS picks Apple's clang, which can't build
the kernel: pass LLVM's explicitly (`desktop.sh` does this for you):

```bash
cmake -B build -DCMAKE_C_COMPILER="$(brew --prefix llvm)/bin/clang" \
               -DCMAKE_ASM_COMPILER="$(brew --prefix llvm)/bin/clang"
```

## Building

### The kernel

```bash
cmake --build build --target os2warp.img   # build/os2warp.img: what QEMU boots
cmake --build build                        # everything: also CMD.EXE, DOSCALLS.DLL,
                                           # the host LX tools (lxbuild, makeexe, makedll), kcc
```

Outputs: `build/os2warp_kernel` (ELF with symbols), `build/os2warp.img`
(the raw image), `build/CMD.EXE` and the other LX programs and DLLs.

The cross-compiler flags live in the root `CMakeLists.txt` (no toolchain
file): `-target aarch64-none-elf -mcpu=cortex-a72 -ffreestanding
-nostdlib -fno-builtin -fno-pie`. `TARGET_PLATFORM` picks the board:

| `TARGET_PLATFORM` | builds | image |
|---|---|---|
| `QEMU` (default) | the full system | `os2warp.img` |
| `RPI3` | a serial shell with storage: the card's FAT boot partition as C:, ext4 as `\mmc0p2` (CD/DIR/TYPE, COPY/DEL/REN/MD/RD) | `kernel8.img`, `make sdcard`: `os2warp-rpi3.img` |
| `BBB` | a small serial-console kernel (ARMv7) | `os2warp-bbb.img` + `uEnv.txt` |
| `BEAGLEV_AHEAD` | a small serial-console kernel (RV64) | `os2warp-beaglev-ahead.img` + `uEnv.txt` |
| `QEMU_RISCV` | the BeagleV kernel for QEMU's riscv64 `virt` | `os2warp-qemu-riscv.img` |

### The userland

Everything above the kernel is cross-compiled with the same clang against
a musl sysroot that `userland/build-musl.sh` builds in
`build/userland/sysroot`. `userland/build-libs.sh` adds the libraries and
writes the cross toolchain the rest uses
(`build/userland/toolchain/aarch64-linux-musl-cc`, `cross.meson`):
static `ET_EXEC` binaries linked at 0x60000000, where the kernel loads
them. Each `userland/build-*.sh` script lists what it needs at its top;
[userland/README.md](../userland/README.md) describes them all.

## Running in QEMU

`scripts/run-vm.sh` boots what's in `build/`:

| option | |
|---|---|
| `--wayland` | a display window (virtio-gpu), USB keyboard and tablet, and the USB stick with the desktop |
| `--hvf` | native speed with Hypervisor.framework (no EL2 for the kernel's own hypervisor) |
| `--usb` | an xHCI controller and a USB keyboard, without the display |
| `--no-disk` | without the C: test disk |
| `--no-build` | don't rebuild first |
| `--gdb` | wait for a debugger on `:1234` |
| `--smp N` | N CPUs (default 4, up to 8; or `SMP=N`) |
| `--test` | run `VM TEST` non-interactively and check its output |

Every run has a network card (QEMU's user networking: the guest is
10.0.2.15, the host 10.0.2.2); `NET_FWD=",hostfwd=tcp::8080-:80"`
forwards host ports in. `RES=1600x900` sets the display size.

CMake has targets too, all with the C: test disk: `run` (serial console
only), `run-testdisk` (the same on one CPU), `run-gui` (a display, for
the in-kernel `GUI`), `run-vm` (EL2, for `VM TEST`), `debug` (paused for
GDB), and `mktestdisk` to build the disk.

```bash
# debugging: QEMU waits on :1234
scripts/run-vm.sh --gdb
lldb build/os2warp_kernel -o "gdb-remote 1234"
```

## Tests

| | |
|---|---|
| `tests/run-host-tests.sh` | the host-side suites below in one command, each skipped with the reason when its tools are missing |
| `userland/build-tests.sh` | builds the Linux-ABI test programs (`userland/tests`: processes, threads, signals, IPC, ptys, `/proc`, demand paging, Wayland, wlroots); run them with `RUNELF \h\name` |
| `userland/os2x86/test/run-tests.sh` | the x86 emulator on the build machine: a freestanding test program, and with OpenWatcom (`WATCOM`, or unpacked in `build/os2x86-test/ow`) real C, C++, conio, DLL, mouse and 12 headless Presentation Manager programs, scripted and their output checked |
| `scripts/test_ext4_driver.sh` | the ext4 write path against `mke2fs`/`e2fsck`/`debugfs` |
| `scripts/test_f2fs_driver.sh` | the f2fs driver against itself |
| `scripts/test_os2x86_arm64.sh` | the x86 emulator built for aarch64-linux-musl (what the OS ships), running OS2TEST.EXE under qemu-aarch64 |
| `scripts/check_btrfs_image.py`, `scripts/hpfsck.py` | independent checkers for btrfs and HPFS images |
| `scripts/run-vm.sh --test` | boots QEMU and checks the hypervisor's guest |

## Repository layout

```
os24arm/
├── CMakeLists.txt         the build: platforms, kernel, LX programs, run targets
├── CONFIG.SYS             the system's configuration (UNIXROOT, RUNWORKPLACE, ...)
├── bootloader/            the Raspberry Pi config.txt and the BeagleBoard uEnv.txt templates
├── kernel/
│   ├── include/
│   └── src/
│       ├── main.c             kernel_main, the shell's commands, MOUNT, DESKTOP, SHUTDOWN
│       ├── mmu.c, mem.c, scheduler.c, gicv3.c
│       ├── linux/             the Linux ABI: system calls, EL0 entry, ELF and LX processes
│       ├── net/               virtio-net, lwIP glue, sockets
│       ├── gui/               virtio-gpu, ramfb, virtio-input, the in-kernel compositor
│       ├── lx_loader.c, lx_dll_loader.c   OS/2 LX programs
│       ├── hyp.c, hyp_entry.S, vgic.c, vm_*.c          the hypervisor
│       ├── fat32.c, ramfs.c, vfs.c, blkdev.c, gpt.c, mbr.c
│       ├── basic.c, ai.c, unixroot.c
│       └── beagle_main.c, bbb_boot.S, beaglev_boot.S, ns16550.c, sdhci.c, qemu_pci.c
├── drivers/usb/           xHCI, USB core, keyboard, mouse/tablet, mass storage
├── drivers/display/       HiDPI display driver: scaling, EDID/DDC, firmware handoff, blitter, damage
├── drivers/video/         the framebuffer on virtio-gpu or ramfb
├── drivers/virtio/        Linux's virtio drivers, for reference (not built)
├── fs/                    hpfs, ext4, btrfs, f2fs
├── os2api/                the OS/2 API (DosOpen, DosFindFirst, drive letters, ...)
├── dos/                   the shell's commands, DOSKEY, DEBUG; CMD.EXE
├── lx/                    host tools that build LX executables and DLLs
├── external/lwip/         lwIP 2.2.0
├── userland/
│   ├── README.md          the user mode in detail: the Linux ABI stage by stage, the desktop, os2x86
│   ├── build-*.sh         musl, libraries, busybox, compositors, RPMs, the shell, tests
│   ├── make-stick.sh      the HPFS USB stick
│   ├── wps/               the Workplace Shell
│   ├── wlr-os2/           wlroots backend for /dev/fb0 and evdev
│   ├── os2x86/            the x86 OS/2 emulator and Presentation Manager
│   ├── apps/              os2cmd (Command Prompt), the applet launcher
│   ├── rootfs/            the stick's files: scripts, help, fonts and terminal settings
│   ├── rpm/               package specs, patches, macros, source checksums
│   └── tests/             Linux-ABI test programs
├── scripts/               desktop.sh, run-vm.sh, disk and stick image builders, checkers
├── tests/                 the host-side test suites in one command (tests/README.md indexes all of them)
├── rexx/                  an early REXX experiment (linked, unused: userland/apps/rexx.c is the REXX)
├── tools/kcc/             the Kayte C Compiler (an alternative cross-compiler, -DUSE_KCC=ON)
├── kayte/                 the Kayte language toolchain (Free Pascal, separate)
├── workplace/, installer/ unfinished Qt fragments (not built: most of their sources are missing)
└── docs/                  these notes; `doxygen` writes html/ here (not committed)
```
