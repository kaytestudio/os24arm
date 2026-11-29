/* drivers/display/simplefb.h - device tree "simple-framebuffer" handoff
 *
 * The Device Tree path of the firmware handoff: a node with
 * compatible = "simple-framebuffer" (usually under /chosen) describing a
 * linear framebuffer the firmware already set up. QEMU's virt machine
 * builds one when the kernel is booted through its UEFI stub; the
 * Raspberry Pi firmware hands an equivalent over its boot channel.
 *
 * The kernel's boot code drops the DTB pointer it is entered with (x0),
 * so whoever wants this path first has to keep that pointer somewhere
 * the kernel can reach; simplefb_from_fdt then does the rest.
 */

#ifndef DRIVERS_DISPLAY_SIMPLEFB_H
#define DRIVERS_DISPLAY_SIMPLEFB_H

#include "types.h"
#include "hidpi_display.h"
#include "fb_blit.h"

/* Find the first simple-framebuffer node in a flattened device tree and
 * fill the mode from it. fmt follows the node's "format" string:
 * a8r8g8b8/x8r8g8b8 -> BLIT_FMT_XRGB8888, a8b8g8r8/x8b8g8r8 ->
 * BLIT_FMT_XBGR8888, r5g6b5 -> BLIT_FMT_RGB565. False when the tree is
 * malformed or has no such node. */
bool simplefb_from_fdt(const void *fdt, display_mode_t *out, blit_pixel_format_t *fmt);

#endif /* DRIVERS_DISPLAY_SIMPLEFB_H */
