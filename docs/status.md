# Status

What works, and what is not there yet. The [README](../README.md) covers
the project as a whole; [building.md](building.md) covers how to build,
run and test.

## Works

Boot in QEMU to the console or the desktop, Linux and OS/2 programs as
processes, the desktop with its folders, editor, browser and terminals
- it opens with a Command Prompt and a BASIC window, and OS/2 programs
run in its windows -, BASIC at the console and as an OS/2 program,
USB keyboards, mice and sticks, networking, packages and a compiler on
the system (programs run by name at the command prompt: the current
directory, then the SET PATH= directories, then /usr/bin), x86 OS/2
text and PM programs. The kernel is developed in
QEMU. The other ports are early and serial-only: the Raspberry Pi one
mounts the card's FAT boot partition as C: and its ext4 partition, with
CD/DIR/TYPE and COPY/DEL/REN/MD/RD; the RISC-V one boots in CI with its
test card, its reads and writes (COPY/DEL/REN/MD/RD through the OS/2
API) verified on both volumes down to the image; the BeagleBone Black
one is smoke-tested in QEMU locally only (no QEMU model of the AM335x).

## Not there yet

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
