/* kernel/include/boot.h - what the boot protocol handed the kernel
 *
 * kernel/src/boot.S parks the entry registers before anything clobbers
 * them; this is the C view. Per the AArch64 boot protocol, x0 holds the
 * flattened device tree's physical address (QEMU's -kernel does, and so
 * does a UEFI stub), 0 when there was none.
 */

#ifndef BOOT_H
#define BOOT_H

#include "types.h"

/* The DTB's physical address from boot entry, 0 if there wasn't one.
 * The kernel identity-maps RAM, so C reads the tree right where it
 * sits (drivers/display/simplefb.h walks it). */
extern unsigned long boot_dtb_addr;

#endif /* BOOT_H */
