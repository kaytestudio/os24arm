# OS/2 Warp 4.52 for ARM64

An OS/2-style operating system for 64-bit ARM, written from scratch in C11
and AArch64 assembly. It boots in QEMU's `virt` machine to an OS/2 command
prompt, then into a desktop in the style of OS/2 Warp 4 — the Workplace
Shell, folders, the WarpCenter, Command Prompt windows, a text editor,
a web browser — and programs of three kinds:

- OS/2 programs built for ARM64 (LX executables: `CMD.EXE`, ...), on
  an OS/2 API of its own (`DOSCALLS.DLL`);
- Linux programs: AArch64 ELF binaries (static or musl-linked) run
  unmodified on a Linux system-call layer — musl, busybox, wlroots,
  foot, binutils and clang/LLVM all run here;
- real x86 OS/2 programs — 32-bit OS/2 2.x-4.x and 16-bit OS/2 1.x,
  text mode and Presentation Manager — through a built-in emulator
  (`os2x86`).

Smaller ports boot to a serial prompt on the Raspberry Pi 3,
BeagleBone Black, BeagleV-Ahead and QEMU's RISC-V `virt` machine.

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

On a Mac:

```bash
brew install llvm lld qemu cmake rpm meson ninja pkg-config bison gperf make
scripts/desktop.sh --hvf
```

This builds everything and boots QEMU into the desktop. The first run
builds LLVM as a package and takes an hour or more. On the desktop,
**Alt+O** opens a Command Prompt and **Ctrl+Esc** the Window List;
closing the window quits QEMU. The kernel's console goes to
`build/serial.log` (`--serial` keeps it in the terminal).

## Documentation

- [Building, running and testing](docs/building.md)
- [The console shell](docs/shell.md)
- [The desktop and programs](docs/desktop-and-programs.md)
- [Storage, networking and the hypervisor](docs/storage-network-hypervisor.md)
- [The HiDPI display driver](docs/display-driver.md)
- [Other boards](docs/boards.md)
- [What works, what doesn't yet](docs/status.md)
- [The user mode stage by stage](userland/README.md)

## License

GPLv3 (`LICENSE`). Third-party code keeps its own license: lwIP
(`external/lwip`), stb_truetype and stb_image (`third_party/` folders),
and the packages the `userland` scripts build from source.
