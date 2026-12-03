/*
 * CMD.EXE: the console shell's command set (dos_commands.c,
 * dos_shell_dispatch) as an OS/2 LX program, built by the CMD_EXE target
 * in the top-level CMakeLists.txt. RUN CMD.EXE runs it in the kernel;
 * from a Command Prompt or the desktop it runs as a process.
 *
 * Its DosOpen, DosRead, ... come from DOSCALLS.DLL, embedded in it
 * (os2api/doscalls_embed.S.in) and loaded at startup
 * (kernel/src/lx_dll_loader.c, os2api/os2_api_import.c). The kernel
 * passes an lx_services table at entry; CMD.EXE hands it to the DLL
 * (DosSetKernelServices), so it uses the kernel's drives, MOUNTed volumes
 * included, its current directory and its USB keyboard. Without the
 * table, the DLL mounts its own copy of the boot disk on first use.
 */

#include "dos.h"
#include "os2_api_import.h"
#include "uart.h"
#include "string.h"
#include "lx_services.h"

#define CMD_LINE_MAX 256

/* "a b" -> a b for every argument, as CMD does for file names; ECHO
 * alone prints its quotes. */
static void unquote_args(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        int len = (int)strlen(a);
        if (len >= 2 && a[0] == '"' && a[len - 1] == '"') {
            a[len - 1] = '\0';
            argv[i] = a + 1;
        }
    }
}

static int cmd_tokenize(char *str, char **tokens, int max_tokens)
{
    int count = 0;
    char *p = str;

    while (*p && count < max_tokens) {
        while (*p == ' ' || *p == '\t')
            p++;

        if (*p == '\0')
            break;

        tokens[count++] = p;

        /* A "quoted part" may hold spaces; the quotes stay in the token
         * (unquote_args() takes them off, except for ECHO). */
        int quoted = 0;
        while (*p && (quoted || (*p != ' ' && *p != '\t'))) {
            if (*p == '"') quoted = !quoted;
            p++;
        }

        if (*p)
            *p++ = '\0';
    }

    return count;
}

/* Case-insensitive match of a command word against an upper-case name. */
static int is_cmd(const char *w, const char *e)
{
    for (; *e; w++, e++)
        if ((*w >= 'a' && *w <= 'z' ? *w - 32 : *w) != *e) return 0;
    return *w == '\0';
}

static int own_disks;    /* 1: DOSCALLS mounted its own copy of the boot disk */

static void cmd_help(void)
{
    uart_puts("\r\nCMD.EXE commands:\r\n"
              "  DIR, TYPE, MORE, COPY, MOVE, DEL/ERASE, REN/RENAME, MD/MKDIR,\r\n"
              "  RD/RMDIR, CD/CHDIR, TREE, FIND, VOL, ATTRIB, CHKDSK, FORMAT,\r\n"
              "  COMP, FC, ECHO, CLS, DATE, TIME,\r\n"
              "  DOSKEY, DEBUG, VER, HELP, EXIT (back to the kernel shell)\r\n");
    uart_puts(own_disks
        ? "Files: DOSCALLS.DLL's own copy of the boot disk (not started by\r\n"
          "the kernel), so volumes MOUNTed in the kernel shell aren't seen.\r\n\r\n"
        : "Files: the kernel's drives, including volumes MOUNTed in its shell.\r\n\r\n");
}

int main(const struct lx_services *svc)
{
    char buffer[CMD_LINE_MAX];

    /* The kernel's keyboard (USB) as a second console input. */
    uart_set_input_services(svc);

    /* Resolves DosOpen/DosRead/... against the embedded DOSCALLS.DLL
     * (see os2api/os2_api_import.h) - it mounts its own storage lazily,
     * on whichever Dos* call touches it first, so there's nothing else
     * to initialize here. */
    if (os2_api_import_init() != 0) {
        uart_puts("\r\nOS/2 Warp ARM64 - CMD.EXE: failed to load DOSCALLS.DLL\r\n");
        return 1;
    }

    /* Work on the kernel's file systems (and start in its directory)
     * rather than DOSCALLS' private copy of the boot disk. */
    own_disks = DosSetKernelServices(svc) != NO_ERROR;

    uart_puts("\r\nOS/2 Warp ARM64 - CMD.EXE\r\n");
    uart_puts(uart_user_services()
        ? "Type HELP for the list of commands, EXIT to end CMD.EXE\r\n"           /* (a process) */
        : "Type HELP for the list of commands, EXIT to return to the kernel shell\r\n");
    uart_puts("Type DOSKEY to enable command history/macros\r\n\r\n");

    for (;;) {
        char prompt[VFS_PATH_MAX + 8];
        dos_prompt(prompt, sizeof prompt);
        dos_read_line(prompt, buffer, sizeof(buffer), NULL);

        /* A DOSKEY macro using $T comes back as multiple '\n'-separated
         * commands - run each one in turn. */
        char *seg = buffer;
        while (*seg) {
            char *nl = strchr(seg, '\n');
            if (nl) *nl = '\0';
            if (*seg) {
                char *argv[16];
                int argc = cmd_tokenize(seg, argv, 16);
                if (argc > 0 && !is_cmd(argv[0], "ECHO")) unquote_args(argc, argv);
                /* EXIT: the kernel called us like a function - return to
                 * its shell (dos_exit() halts, which is right only for
                 * the built-in shell). */
                if (argc > 0 && is_cmd(argv[0], "EXIT")) {
                    uart_puts("\r\n");
                    return 0;
                }
                if (argc > 0 && is_cmd(argv[0], "VER")) {
                    uart_puts("\r\nOS/2 Warp Version 4.52 (ARM64 Edition) - CMD.EXE\r\n\r\n");
                } else if (argc > 0 && (is_cmd(argv[0], "HELP") || is_cmd(argv[0], "?"))) {
                    cmd_help();
                } else if (argc > 0 && !dos_shell_dispatch(argc, argv)) {
                    uart_puts("Bad command or file name: ");
                    uart_puts(argv[0]);
                    uart_puts("\r\n");
                }
            }
            if (!nl) break;
            seg = nl + 1;
        }
    }

    return 0;
}
