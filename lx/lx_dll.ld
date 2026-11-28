/* lx/lx_dll.ld - link script for LX DLLs (add_lx_dll(), DOSCALLS.DLL)
 *
 * DLLs link at LX_DLL_LOAD_BASE: the program that loads one
 * (kernel/src/lx_dll_loader.c) is already at LX_LOAD_BASE. As in
 * lx_app.ld, the link address is the load address (no fixups), and code
 * and data are 2MB apart (LX_DLL_CODE_REGION_SIZE) to be mapped RX and
 * RW+NX.
 *
 * Must match LX_DLL_LOAD_BASE/LX_DLL_CODE_REGION_SIZE in
 * kernel/include/lx_dll_loader.h.
 */

SECTIONS
{
    . = 0x4A000000;

    .text : {
        *(.text*)
    }

    .rodata : {
        *(.rodata*)
    }

    /* Pad up to the next 2MB boundary (must match LX_DLL_CODE_REGION_SIZE
     * and the split offset makedll is invoked with - see the top-level
     * CMakeLists.txt) before .data begins. Uses ALIGN() (monotonic -
     * never moves `.` backward) rather than a hardcoded jump, so the
     * ASSERT below can actually catch code/rodata overflowing the region
     * instead of silently overlapping the data object that would follow. */
    . = ALIGN(0x200000);
    /* Bare ASSERT(...) as a standalone statement confuses lld's linker-
     * script parser (it stops recognizing the .data section that
     * follows) - the "assign to `.`" expression form works with both
     * lld and GNU ld. */
    . = ASSERT((. - 0x4A000000) <= 0x200000,
               "LX DLL .text+.rodata exceeds the 2MB code region (lx/lx_dll.ld / LX_DLL_CODE_REGION_SIZE)");

    .data : {
        *(.data*)
    }

    .bss : {
        *(.bss*)
        *(COMMON)
    }

    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
    }
}
