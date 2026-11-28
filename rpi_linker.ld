/* rpi_linker.ld - the Raspberry Pi 3 kernel (kernel8.img), which the
 * firmware loads at 0x80000. */

OUTPUT_FORMAT("elf64-littleaarch64")
OUTPUT_ARCH(aarch64)
ENTRY(_start)

SECTIONS
{
    . = 0x80000;

    .text : {
        KEEP(*(.text.boot))
        *(.text*)
    }
    
    .rodata : {
        *(.rodata*)
    }
    
    .data : {
        *(.data*)
    }
    
    /* rpi_boot.S clears it 8 bytes at a time: both ends 8-byte aligned */
    .bss (NOLOAD) : ALIGN(16) {
        _bss_start = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(16);
        _bss_end = .;
    }
    
    /* Stack grows down from here */
    . = ALIGN(16);
    _end = .;
    
    /* Discard unnecessary sections */
    /DISCARD/ : {
        *(.comment)
        *(.gnu*)
        *(.note*)
        *(.eh_frame*)
    }
}
