# The console shell

The kernel's shell (`kernel/src/main.c`, `dos/dos_commands.c`) runs on the
serial console and, through `/dev/os2cmd`, in every OS/2 Command Prompt
window on the desktop:

```
[C:\]> dir
[C:\]> mount usb0p1 \h
usb0p1 is drive D: (HPFS)
[C:\]> d:
[D:\]> ping example.com
```

| command | |
|---|---|
| `DIR`, `TREE`, `TYPE`, `MORE`, `FIND` | list and show files (`/A` shows hidden and system ones) |
| `COPY`, `MOVE`, `DEL`/`ERASE`, `REN`, `MD`, `RD`, `CD`, `ATTRIB` | files and directories (wildcards) |
| `COMP`, `FC` | compare files, by byte or by line |
| `VOL`, `CHKDSK` | the volume, its size and free space; for HPFS, a full check |
| `D:` | change drive: C: is the system volume, D:, E:, ... the volumes mounted after it |
| `MOUNT`, `UMOUNT` | `MOUNT` lists the block devices; `MOUNT usb0p1 \h` mounts an HPFS or FAT volume as the next drive |
| `JOIN` | `JOIN D: C:\D` shows drive D: as the directory `C:\D` too, hidden and system entries included (made if missing, must be empty); `JOIN D: /D` undoes it, `JOIN` lists them; CONFIG.SYS's `SET JOIN=D: C:\D` does it whenever D: is mounted |
| `USB` | the USB devices |
| `DESKTOP [layout [variant]]` | start the desktop (`DESKTOP de nodeadkeys`) |
| `SHUTDOWN` | end the programs, unmount every drive cleanly, power off |
| `RUN prog.EXE` | an OS/2 LX program (`RUN CMD.EXE`) |
| `RUNELF \path\prog args` | a Linux program (`RUNELF \h\busybox sh`) |
| `PING`, `IFCONFIG`, `HOST` | the network |
| `VM STATUS`, `VM TEST` | the hypervisor |
| `MEM`, `IFS`, `VER`, `DATE`, `TIME`, `ECHO`, `CLS` | |
| `DOSKEY` | history and macros (arrows, F7/F8/F9, `name=text`, `$1`-`$9`, `$*`, `$T`) |
| `BASIC`, `DEBUG`, `AI` | see below |
| `GUI` | the older in-kernel compositor (four switchable workplaces), a fallback |
| `HELP` | the list |

## REXX

As on OS/2, a `.CMD` file that begins with a `/*` comment is a REXX
program: type its name (`HELLO` runs `HELLO.CMD`). The interpreter is
`userland/apps/rexx.c`, classic REXX with:

- all the instructions (DO, SELECT, PARSE templates, PROCEDURE EXPOSE,
  SIGNAL, INTERPRET), stems and REXX arithmetic;
- about 60 built-in functions, with LINEIN/LINEOUT file I/O;
- the common RexxUtil functions: RxFuncAdd and SysLoadFuncs, SysFileTree,
  SysFileSearch, SysMkDir, SysRmDir, SysFileDelete, SysTempFileName,
  SysSearchPath, SysDriveMap, SysSleep, SysGetKey, SysCls, and SysIni on
  OS/2's binary .INI files (the USER and SYSTEM profiles os2x86's PM
  programs use);
- condition traps: SIGNAL ON SYNTAX/NOVALUE/ERROR/HALT, CALL ON ERROR,
  CONDITION();
- the data queue: PUSH, QUEUE, PULL and `'command | RXQUEUE'`.

Paths are OS/2 paths (`D:\NOTES\*.TXT`). A routine that isn't internal or
built in is looked up as another .CMD file. Other clauses go to the OS/2
shell as commands, with RC set to the result. `rexx -e 'say 2**10'` runs
one line.

## Programs in a Command Prompt

In a Command Prompt window, a name the shell doesn't know runs as a
program in the current directory (`ls -l`, `vi notes.txt`, busybox
applets, anything on `$PATH`); `START prog` opens it in a new window and
`START /PM prog` starts a graphical one. Commands that take over the
console (`RUN`, `RUNELF`, `DEBUG`, `BASIC`, `UMOUNT`, ...) stay on the
serial console.

## BASIC, DEBUG and AI

BASIC is a QuickBASIC-style interpreter (`kernel/src/basic.c`).
Type `BASIC` to start it and `BYE` to leave. It supports:

- line numbers, `LIST`, `RUN`, `NEW`, `RENUM`;
- `PRINT`, `INPUT`, `LET`;
- block `IF`, `SELECT CASE`, `FOR`, `WHILE`, `DO ... LOOP`;
- `GOTO`, `GOSUB`, `ON ... GOTO`;
- `READ`/`DATA`, one-dimensional arrays, `CONST`, `SWAP`;
- `CLS`, `LOCATE`, `COLOR`;
- string and numeric functions (`MID$`, `INSTR`, `HEX$`, `SQR`, `RND`,
  `INKEY$`, ...).

```basic
10 FOR I = 1 TO 10 : PRINT I * I : NEXT I
RUN
```

DEBUG is a memory monitor in the style of DEBUG.COM. It has dump,
enter, fill, compare, move, search and hex arithmetic over the flat 64-bit
address space, shows the AArch64 registers, and has `U` (unassemble) and
`A` (assemble) for AArch64 (`dos/a64.c`: the integer instructions,
floating point and Advanced SIMD, in LLVM's syntax - immediates take `#`,
a bare number is a hex address). The disassembler gives llvm-objdump's
text for every instruction of the kernel, busybox and musl, FP/SIMD
included, and assembling its output gives each word back
(`dos/tests/test_a64.sh`). `G [=address]
[breakpoints]`, `T [=address] [count]` and `P` run code at EL1 with a
register set of their own (`R` shows it, `R x0 1234` sets one): the
processor's hardware breakpoints (in read-only code too), single steps,
and a return to DEBUG when the code returns; a fault says what it was. The
2 MB block the code is in is made executable first, if it wasn't. `?`
lists its commands; the x86-only ones say so.

AI counts the commands you use in a session. `AI STATUS` summarises
the session, `AI STATS` lists the counts, and `AI TIP` suggests a command
you haven't used yet.
