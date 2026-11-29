/* kernel/src/boot_args.c - the boot protocol's registers, parked by
 * kernel/src/boot.S at entry (x0 there, the DTB's address). A
 * definition in C rather than boot.S's .data so every aarch64 kernel
 * target links it - the RPi one enters through rpi_boot.S, which never
 * writes it, leaving it 0. The section attribute is load-bearing: the
 * symbol must sit in .data, which boot.S's store precedes and
 * el1_entry's BSS clear comes after - and GCC silently demotes even an
 * explicitly zero-initialized definition to .bss without it (the fwfb
 * smoke boot found that). */

#include "boot.h"

unsigned long boot_dtb_addr __attribute__((section(".data"))) = 0;
