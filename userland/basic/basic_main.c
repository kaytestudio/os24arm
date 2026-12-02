/*
 * userland/basic/basic_main.c - BASIC.EXE: the BASIC interpreter
 * (kernel/src/basic.c) as an OS/2 LX program, built by the BASIC_EXE
 * target in the top-level CMakeLists.txt, like CMD.EXE is.
 *
 * It needs no DOSCALLS.DLL: everything it does is console I/O, and
 * uart.c - compiled from the same source the kernel builds - does that
 * through the lx_services table the kernel passes at entry: stdin and
 * stdout as a process, the UART at the console. So the one interpreter
 * runs everywhere: the kernel's own `basic` command (kernel/src/main.c),
 * RUN \BASIC.EXE at the console, `basic` in a Command Prompt window
 * (os2cmd runs OS/2 programs with the terminal raw) and the desktop's
 * BASIC object, which opens one with the desktop.
 */

#include "uart.h"
#include "lx_services.h"
#include "basic.h"

int main(const struct lx_services *svc)
{
    /* The kernel's keyboard (USB) as a second console input. */
    uart_set_input_services(svc);

    basic_run();
    return 0;
}
