/*
 * The loader for OS/2 LX executables built by this project (lx/lx_app.ld,
 * lx/lxbuilder.c): two objects and no fixups. Code (.text, .rodata) goes
 * to LX_LOAD_BASE, mapped RX; data (.data, .bss) 2MB on, mapped RW+NX.
 * It isn't a general LX loader: no fixups, imports or other layouts.
 *
 * A program runs one of two ways: RUN at the console calls it in the
 * kernel (lx_exec_file, lx_exec_image), and a program started from the
 * desktop or a Command Prompt runs as a process at EL0, placed in its
 * own address space (lx_check_image, lx_place_image; kernel/src/linux).
 */

#ifndef LX_LOADER_H
#define LX_LOADER_H

#include "types.h"

/* Must match lx/lx_app.ld and kernel/src/mmu.c's mapping of this window,
 * which is clear of the kernel, its heap and blkdev.c's RAM disk window
 * (0x44000000, 24MB). lx_app.ld fails the link if a program's code
 * outgrows LX_CODE_REGION_SIZE. */
#define LX_LOAD_BASE         0x48000000UL
#define LX_CODE_REGION_SIZE  (2u * 1024u * 1024u)
#define LX_LOAD_MAX_SIZE     (16u * 1024u * 1024u)
#define LX_DATA_REGION_SIZE  (LX_LOAD_MAX_SIZE - LX_CODE_REGION_SIZE)
#define LX_DATA_LOAD_BASE    (LX_LOAD_BASE + LX_CODE_REGION_SIZE)

#define LX_ERR_IO        -1  /* couldn't read/stat the file */
#define LX_ERR_BADMAGIC  -2  /* not an LX file (or corrupt) */
#define LX_ERR_BADCPU    -3  /* not built for ARM64 */
#define LX_ERR_TOOBIG    -4  /* image too large for the load window */
#define LX_ERR_NOMEM     -5  /* mem_alloc failed */

/* Load the LX .EXE at path and call its entry point in the kernel (RUN).
 * Returns what it returns, which may be never (CMD.EXE keeps the
 * console), or a negative LX_ERR_*. */
int lx_exec_file(const char *path);

/* For running an LX program as a process (kernel/src/linux/linux.c):
 * check an image (its entry offset in the code object, the objects'
 * sizes), then copy its objects to LX_LOAD_BASE / LX_DATA_LOAD_BASE in
 * the address space that's active. 0 or a negative LX_ERR_*. */
typedef struct {
    uint32_t entry;          /* offset into the code object */
    uint32_t code_size;
    uint32_t data_size;
} lx_image_info_t;
int lx_check_image(const void *image, uint32_t image_size, lx_image_info_t *info);
int lx_place_image(const void *image, uint32_t image_size);
/* The kernel shell's current directory (a VFS path): where RUN starts one. */
void lx_shell_cwd(char *buf, uint32_t size);

/* Load and run an LX image already sitting in memory (e.g. embedded in
 * the kernel image via .incbin). Same semantics as lx_exec_file(). */
int lx_exec_image(const void *image, uint32_t image_size);

#endif /* LX_LOADER_H */
