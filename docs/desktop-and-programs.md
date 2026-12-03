# The desktop and programs

## The desktop

The Workplace Shell (`userland/wps`) is a Wayland compositor in C++17 on
wlroots, built with the system's own libc++. It looks and works like OS/2
Warp 4:

- The desktop: OS/2 System, the Assistance Center, Connections,
  Drives, Command Prompt, Drive D, Programs, Window List, Shut Down and
  the Shredder; objects can be moved and the layout is kept
  (`\OS2\WPS.INI` on the stick).
- The WarpCenter along the top: the system menu, the Window List,
  Command Prompt, Drives, Programs, the active window and the clock.
- OS/2 frames on every window: the title bar, the system menu, hide,
  maximize and close buttons, a 3D border to resize by.
- Folders of the real directories, in Icon, Tree and Details views,
  sorted by name, type, size or date. Drag and drop moves on the same drive
  and copies across drives, as OS/2 does (Shift forces a move, Ctrl a copy).
  There are also shadows, a Startup folder, rename, delete through the
  Shredder, multiple selection and keyboard navigation.
- Settings notebooks: the background colour and pattern, title bar
  colours, and the screen's scale (2x for Retina displays).
- The System Editor: a text editor that shares the clipboard with the
  other programs.
- WebExplorer: a web browser built into the shell. It shows text,
  links, forms and pictures over HTTP and HTTPS, with some CSS and cookies.
- Connections: TCP/IP status, Ping and Telnet.
- The Assistance Center: the help, from `userland/rootfs/help`.

The kernel starts the desktop by itself (`CONFIG.SYS`: `SET
RUNWORKPLACE=C:\OS2\PMSHELL.EXE`). The serial console goes to
`build/serial.log`; with `--serial` it stays in the terminal, where a key
in the first seconds keeps the console instead. On the desktop: **Alt+O** a
Command Prompt, **Alt+P** the programs, **Ctrl+Esc** the Window List,
**Alt+Shift+Q** back to the console. Shut Down on the desktop unmounts
everything cleanly before QEMU exits.

Terminals are [foot](https://codeberg.org/dnkl/foot) running `os2cmd`, so
every terminal is an OS/2 Command Prompt; fuzzel is the program launcher.
Keyboard layouts come from xkeyboard-config, with dead keys and Compose.

[userland/README.md](../userland/README.md) (stage 6) has the details.

## Programs

### Linux programs

The kernel runs AArch64 Linux ELF binaries at EL0 and implements the
Linux system calls itself (`kernel/src/linux/linux.c`). It provides:

- Static and dynamic executables: `ET_EXEC` at their address, and
  position-independent ones (`ET_DYN`, at 0x60000000); a program naming
  an interpreter (`PT_INTERP`) gets it loaded beside it (musl's `libc.so`,
  `ld-musl-aarch64.so.1`, built by `userland/build-dynamic.sh`, in the
  stick's `\lib` - UNIXROOT's `/lib`), which then loads its shared
  libraries; `dlopen`/`dlsym` and TLS in shared libraries work
  (`dyntest`).
- Processes, each with its own address space, preemptively scheduled
  (10 ms, GICv3 timer), with demand paging. SMP: every CPU QEMU gives
  the machine (PSCI CPU_ON, up to 8) runs programs' threads at once - 4
  spinning threads take about as long as one, under TCG and HVF alike -
  while the kernel itself runs on one CPU at a time (a big kernel lock,
  `kernel/src/smp.c`); `/proc/cpuinfo`, `/proc/stat` and
  `sched_getaffinity` show them all. `fork`, `vfork`/`posix_spawn`,
  `execve`, `wait4` and `#!` scripts all work.
- Threads: `clone` with `CLONE_THREAD`, futexes and TLS.
- Signals: Linux-layout signal frames, `SA_RESTART`, process groups and
  sessions.
- Events and IPC: `poll`/`ppoll`/`pselect6`, `epoll`, `eventfd`,
  `timerfd`, `signalfd`, pipes, `AF_UNIX` sockets with `SCM_RIGHTS` -
  streams, datagrams and `SOCK_SEQPACKET` (`sendto`/`recvfrom` by name, `connect`,
  socketpairs; busybox's `syslogd -L` and `logger` over `/dev/log`).
- Shared memory: `memfd_create` and `MAP_SHARED`, `/dev/shm`.
- Terminals: the console and pseudo-terminals, with termios.
- `/proc`: enough for busybox's `ps`, `top`, `free` and `df`.
- Devices: `/dev/fb0` (fbdev) and `/dev/input/event*` (evdev), which
  the desktop's wlroots backend (`userland/wlr-os2`) uses.
- Networking: AF_INET and AF_INET6 sockets.

What runs on it: busybox 1.37 (ash and its applets), libwayland, wlroots
0.19, tinywl, cage, dwl, foot, fuzzel, and as RPM packages
(`userland/rpm/*.spec`, installed with `rpm -i` from `\OS2\RPMS` or a
repository on the host) GNU binutils, GNU make, tcc and clang/lld 23.
So `clang hello.c -o hello` and `clang++ -O2 x.cpp -o x` work on the
system itself.

### OS/2 programs for ARM64

OS/2 LX executables containing AArch64 code are built on the host by the
`lx/` tools (`lxbuild`, `makeexe`, `makedll`). They run as processes, at
EL0 in their own address space, and call the system through the
`lx_services` table and `DOSCALLS.DLL`. `CMD.EXE` (`dos/cmd_main.c`) is
the same command set as the console shell, built as a standalone OS/2
program. `KAYTEVM.EXE` is another such program. Type `CMD` in a prompt,
`RUN CMD.EXE` on the console, or double-click one in a folder.

### x86 OS/2 programs

`userland/os2x86` runs real OS/2 executables built for x86 on this ARM
system: 32-bit OS/2 2.x-4.x programs (LX) and 16-bit OS/2 1.x programs
(NE: text and Presentation Manager, their DLLs, threads and
semaphores). The kernel hands any x86 LX image to it as if it were a
`#!/h/OS2/os2x86` script. It contains:

- an i386 interpreter with the x87, 16-bit code and OS/2's tiled LDT
  (for the 16-bit KBD/VIO/MOU calls the C runtimes use);
- an LX loader, with fixups, EXEPACK, and the program's own DLLs;
- about 100 DOSCALLS/NLS/MSG/QUECALLS/SESMGR calls, done with this
  system's own: files, memory, threads, semaphores, exceptions,
  `DosExecPgm`, sessions and queues;
- Presentation Manager, drawn into Wayland windows that the Workplace
  Shell frames:
  - windows, message queues, painting, timers and message boxes;
  - resources: menus, dialogs, accelerators and string tables;
  - the controls: buttons, entry fields, list boxes, combo boxes, scroll
    bars, the MLE, spin buttons, sliders, circular sliders, value sets,
    notebooks and containers (icon, name, text, details and tree views,
    editing in place), owner-drawn items;
  - GPI text in any size (DejaVu fonts); lines, arcs, polygons, areas
    and paths with line types, patterns and mixes; markers; bitmaps,
    BitBlt, memory presentation spaces, icons and pointers;
  - the clipboard, shared with the desktop's, and drag and drop between
    a program's windows;
  - profiles (OS2.INI and programs' own .INI files, in OS/2's format), the
    help manager with an IPF viewer for .HLP/.INF files (`os2x86 --view`),
    and the standard file and font dialogs.

OS/2 system DLLs it doesn't have load as stubs. A call it doesn't
implement prints one line and fails, and `OS2X86_TRACE=1` traces every
call. `scripts/desktop.sh --os2-demos` puts its test programs on the
stick: real C, C++ and PM programs compiled with OpenWatcom. The details
are in [userland/README.md](../userland/README.md).
