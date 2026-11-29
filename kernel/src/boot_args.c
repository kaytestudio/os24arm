/* kernel/src/boot_args.c - the boot protocol's registers, parked by
 * kernel/src/boot.S at entry (x0 there, the DTB's address). A
 * definition in C rather than boot.S's .data so every aarch64 kernel
 * target links it - the RPi one enters through rpi_boot.S, which never
 * writes it, leaving it 0. */

#include "boot.h"

unsigned long boot_dtb_addr;
