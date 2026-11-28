/* lx/lx_app.ld - link script for LX programs (add_lx_executable(),
 * CMD.EXE, KAYTEVM.EXE in the top-level CMakeLists.txt)
 *
 * Programs link at LX_LOAD_BASE (kernel/include/lx_loader.h), the address
 * they're loaded at, so the loader copies each object as it is, with no
 * fixups. Code (.text, .rodata) and data (.data, .bss) are 2MB apart
 * (LX_CODE_REGION_SIZE), so they can be mapped RX and RW+NX; the build
 * extracts each with objcopy and makeexe makes them the two LX objects.
 */

ENTRY(main)

SECTIONS
{
    . = 0x48000000;

    .text : {
        *(.text*)
    }

    .rodata : {
        *(.rodata*)
    }

    /* Pad up to the next 2MB boundary (must match LX_CODE_REGION_SIZE,
     * kernel/include/lx_loader.h, and the split offset makeexe is invoked
     * with - see the top-level CMakeLists.txt) before .data begins. Uses
     * ALIGN() (monotonic - never moves `.` backward) rather than a
     * hardcoded jump, so the ASSERT below can actually catch code/rodata
     * overflowing the region instead of silently overlapping the data
     * object that would follow. */
    . = ALIGN(0x200000);
    /* Bare ASSERT(...) as a standalone statement confuses lld's linker-
     * script parser (it stops recognizing the .data section that
     * follows) - the "assign to `.`" expression form works with both
     * lld and GNU ld. */
    . = ASSERT((. - 0x48000000) <= 0x200000,
               "LX app .text+.rodata exceeds the 2MB code region (lx/lx_app.ld / LX_CODE_REGION_SIZE)");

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
