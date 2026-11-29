/* drivers/display/gop_hook.h - UEFI GOP framebuffer handoff
 *
 * How a UEFI boot stub hands the kernel a display: a gop_handoff_t left
 * in memory the kernel can reach, installed with gop_hook_install() before
 * anything draws. Field names follow EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE.
 * Note boot.S drops QEMU's handoff registers (x0) on the way down to EL1
 * today, so a stub path must park the pointer in a fixed symbol first;
 * the Device Tree path (simplefb.h) has the same requirement.
 */

#ifndef DRIVERS_DISPLAY_GOP_HOOK_H
#define DRIVERS_DISPLAY_GOP_HOOK_H

#include "types.h"
#include "hidpi_display.h"
#include "fb_blit.h"

#define GOP_HANDOFF_VERSION 1U

/* EFI_GRAPHICS_OUTPUT_PIXEL_INFORMATION's masks. */
typedef struct {
    uint32_t red_mask, green_mask, blue_mask, reserved_mask;
} gop_pixel_bitmask_t;

typedef struct {
    uint32_t version;               /* GOP_HANDOFF_VERSION */
    uint32_t struct_size;           /* sizeof(gop_handoff_t), sanity-checked */
    display_u64_t framebuffer_base; /* FrameBufferBase (physical) */
    display_u64_t framebuffer_size;
    uint32_t horizontal_resolution;
    uint32_t vertical_resolution;
    uint32_t pixels_per_scan_line;  /* in pixels, not bytes */
    gop_pixel_bitmask_t pixel_info;
    display_u64_t edid_addr;        /* physical, of EFI_EDID_DISCOVERED's block */
    uint32_t edid_size;             /* 0 or EDID_BLOCK_SIZE, no partial blocks */
} gop_handoff_t;

/* A boot stub calls this once, before the kernel starts drawing. The
 * struct is copied into static storage, so the stub's memory can be
 * reused afterwards. False on a version/size mismatch. */
bool gop_hook_install(const gop_handoff_t *handoff);

/* The handed-off mode, or false when no stub provided one (or the masks
 * match no blitter format). fmt is derived from the masks; edid, when
 * not NULL, receives the stub's EDID block if the stub found one. */
bool gop_hook_mode(display_mode_t *out, blit_pixel_format_t *fmt, uint8_t *edid);

#endif /* DRIVERS_DISPLAY_GOP_HOOK_H */
