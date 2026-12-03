/**
 * @file dos.h
 * @brief DOS-style command implementations
 *
 * Each takes (argc, argv), like the kernel shell's cmd_* handlers, and
 * uses only the OS/2 API (DosOpen, DosFindFirst, ...), never vfs_*, so
 * the same code works in CMD.EXE over DOSCALLS.DLL.
 */

#ifndef DOS_H
#define DOS_H

void dos_dir(int argc, char **argv);
void dos_echo(int argc, char **argv);
void dos_cls(int argc, char **argv);
void dos_exit(int argc, char **argv);
void dos_type(int argc, char **argv);
void dos_copy(int argc, char **argv);
void dos_move(int argc, char **argv);
void dos_tree(int argc, char **argv);
void dos_find(int argc, char **argv);
void dos_more(int argc, char **argv);
void dos_date(int argc, char **argv);
void dos_time(int argc, char **argv);
void dos_del(int argc, char **argv);
void dos_ren(int argc, char **argv);
void dos_md(int argc, char **argv);
void dos_rd(int argc, char **argv);
void dos_cd(int argc, char **argv);
void dos_vol(int argc, char **argv);
void dos_attrib(int argc, char **argv);
void dos_chkdsk(int argc, char **argv);
void dos_format(int argc, char **argv);
void dos_doskey(int argc, char **argv);
void dos_comp(int argc, char **argv);
void dos_fc(int argc, char **argv);
void dos_debug(int argc, char **argv);

/**
 * Full CMD.EXE-style dispatcher for the command set above (with the usual
 * DOS aliases: ERASE/DEL, RENAME/REN, MKDIR/MD, RMDIR/RD, CHDIR/CD).
 * Returns 1 and executes the command if argv[0] names one of the commands
 * above, 0 if it doesn't recognize argv[0] (caller should try its own
 * built-ins or report "Bad command"). Uppercases argv[0] in place.
 *
 * Shared by the in-kernel shell (kernel/src/main.c) and the standalone
 * CMD.EXE build (dos/cmd_main.c) so both use identical command handling.
 */
int dos_shell_dispatch(int argc, char **argv);
extern int dos_cmd_rc;                /* the last command's result: 0, or an error code */

/**
 * Both shells' command-line reader: one line from the UART into buffer
 * (NUL-terminated; returns its length), with DOSKEY's history, editing
 * and macros once DOSKEY has been run (see dos_doskey()). A $T macro
 * comes back as several '\n'-separated commands: run each in turn.
 *
 * idle, if not NULL, is called whenever no key is waiting (the kernel
 * shell polls USB, the network and the GUI's hotkeys there).
 */
typedef void (*dos_idle_fn)(void);

/* A VFS path the way the user sees it, with its drive letter:
 * "/h/fonts" -> "D:\fonts" when the volume mounted at \h is D:. */
void dos_display_path(const char *vfs_path, char *out, int out_size);
/* The command prompt for the current directory: "[C:\h]> ". */
void dos_prompt(char *out, int out_size);
int dos_read_line(const char *prompt, char *buffer, int max_len, dos_idle_fn idle);

#endif /* DOS_H */
