# OS/2 Warp 4.52 for ARM64

An OS/2-style operating system for 64-bit ARM, written from scratch in C11
and AArch64 assembly. It boots in QEMU's `virt` machine to an OS/2 command
prompt, and from there into a desktop in the style of OS/2 Warp 4: the
Workplace Shell, with folders, the WarpCenter, Command Prompt windows, a
text editor, a web browser, and programs of three kinds:

- OS/2 programs built for ARM64 (LX executables: `CMD.EXE`, ...), on
  an OS/2 API of its own (`DOSCALLS.DLL`);
- Linux programs: AArch64 Linux ELF binaries (static, or dynamically
  linked against musl) run unmodified on a Linux system-call layer, so
  musl, busybox, wlroots, foot, GNU binutils and clang/LLVM all run here;
- real x86 OS/2 programs: 32-bit OS/2 2.x-4.x ones and 16-bit OS/2
  1.x ones, text mode and Presentation Manager, through a built-in
  emulator (`os2x86`).

Smaller ports boot to a serial prompt on the Raspberry Pi 3, the
BeagleBone Black (ARMv7), the BeagleV-Ahead (RISC-V) and QEMU's RISC-V
`virt` machine.

```
                 ┌──────────────────────── the desktop ──────────────────────────┐
                 │ Workplace Shell (wlroots compositor, C++)   foot   fuzzel  ...  │
                 │ OS/2 Command Prompts (os2cmd)    x86 OS/2 PM and text programs │
                 │                                   (os2x86: i386 + OS/2 API + PM)│
EL0  ────────────┼── Linux ABI (svc #0) ──────────────── LX programs (lx_services) ─┤
                 │ musl, busybox, wayland, wlroots, binutils, clang      CMD.EXE   │
                 └────────────────────────────────────────────────────────────────┘
EL1  kernel: processes, threads, demand paging, signals, epoll, Unix sockets, ptys,
     /proc, fbdev, evdev  ·  OS/2 shell and API (DosOpen ...), LX loader
     VFS: HPFS, FAT16/32, ext4, btrfs, f2fs, ramfs  ·  lwIP (IPv4 + IPv6)
     drivers: PL011, GICv3 timer, virtio-gpu/ramfb, virtio-input,
              xHCI (USB keyboard, mouse/tablet, mass storage)
EL2  a small hypervisor (VM command) when QEMU gives the kernel EL2
```

## Quick start

On a Mac with Homebrew:

```bash
brew install llvm lld qemu cmake rpm meson ninja pkg-config bison gperf make
scripts/desktop.sh --hvf
```

This builds everything and boots QEMU into the desktop. The first run
builds LLVM as a package and takes an hour or more. On the desktop,
**Alt+O** opens a Command Prompt and **Ctrl+Esc** the Window List;
**Ctrl+A X** in the terminal quits QEMU.

## Documentation

- [Building, running and testing](docs/building.md): prerequisites,
  CMake targets and platforms, `run-vm.sh`, the tests, the repository
  layout
- [The console shell](docs/shell.md): commands, REXX, BASIC and DEBUG
- [The desktop and programs](docs/desktop-and-programs.md): the
  Workplace Shell, the Linux ABI, LX programs, os2x86
- [Storage, networking and the hypervisor](docs/storage-network-hypervisor.md)
- [The HiDPI display driver](docs/display-driver.md): scaling, EDID, the firmware handoffs, the blitter
- [Other boards](docs/boards.md): Raspberry Pi 3, BeagleBone Black,
  BeagleV-Ahead, QEMU RISC-V
- [`userland/README.md`](userland/README.md): the user mode stage by stage

## Status

Works: boot in QEMU to the console or the desktop, Linux and OS/2
programs as processes, the desktop with its folders, editor, browser and
terminals, USB keyboards, mice and sticks, networking, packages and a
compiler on the system, x86 OS/2 text and PM programs. The kernel is
developed in QEMU. The other ports are early and serial-only: the
Raspberry Pi one has five commands and no storage, and the BeagleBoard
and RISC-V ones are smoke-tested in QEMU only.

Not there yet:

- Storage: the btrfs extent and checksum trees; checking f2fs against
  real f2fs-tools.
- The kernel: finer-grained locking than the one big kernel lock
  (system calls from different CPUs wait for each other); glibc-linked
  programs (musl's dynamic linker only).
- Graphics: GPU acceleration (the desktop renders with pixman).
- os2x86: PM drag and drop between programs (within one works), and
  the rest of OS/2's API (multimedia, ...).
- Other: SVE/SME and ARMv8.3+'s complex-number and dot-product forms
  in DEBUG's U and A; RexxUtil's less used functions (extended
  attributes, WPS objects), and REXX strings holding NUL bytes (they're C
  strings, so `'00'x` and binary .INI values with a zero byte end at the
  first NUL).

## License

GPLv3, see `LICENSE`. Third-party code keeps its own license: lwIP
(`external/lwip`), stb_truetype and stb_image (`third_party/` folders),
and the packages built from source by the `userland` scripts.
