/* drivers/display/gop_hook.c - UEFI GOP framebuffer handoff */

#include "gop_hook.h"
#include "edid.h"

static gop_handoff_t g_gop;
static bool g_gop_installed;

bool gop_hook_install(const gop_handoff_t *handoff)
{
    if (!handoff || handoff->version != GOP_HANDOFF_VERSION ||
        handoff->struct_size != (uint32_t)sizeof(gop_handoff_t))
        return false;

    g_gop = *handoff;
    g_gop_installed = true;
    return true;
}

static blit_pixel_format_t gop_fmt_from_masks(const gop_pixel_bitmask_t *m)
{
    if (m->red_mask == 0xF800U && m->green_mask == 0x07E0U && m->blue_mask == 0x001FU)
        return BLIT_FMT_RGB565;
    /* UEFI's default 32-bit modes come in both byte orders; tell them
     * apart by which mask holds red. Anything else falls back to XRGB. */
    if (m->red_mask == 0x000000FFU && m->blue_mask == 0x00FF0000U)
        return BLIT_FMT_XBGR8888;
    return BLIT_FMT_XRGB8888;
}

bool gop_hook_mode(display_mode_t *out, blit_pixel_format_t *fmt, uint8_t *edid)
{
    if (!g_gop_installed || !out || !fmt)
        return false;

    blit_pixel_format_t f = gop_fmt_from_masks(&g_gop.pixel_info);
    uint32_t bpp = blit_bytes_per_pixel(f);
    if (bpp == 0U || g_gop.horizontal_resolution == 0U || g_gop.vertical_resolution == 0U)
        return false;

    out->width_px = g_gop.horizontal_resolution;
    out->height_px = g_gop.vertical_resolution;
    out->stride_bytes = g_gop.pixels_per_scan_line * bpp;
    out->width_mm = 0U;
    out->height_mm = 0U;
    out->framebuffer_addr = g_gop.framebuffer_base;
    *fmt = f;

    /* The kernel identity-maps RAM, so the stub's physical EDID reads
     * directly; anything below a full block is ignored. */
    if (edid && g_gop.edid_addr != 0U && g_gop.edid_size >= EDID_BLOCK_SIZE) {
        const uint8_t *src = (const uint8_t *)(uintptr_t)g_gop.edid_addr;
        for (uint32_t i = 0; i < EDID_BLOCK_SIZE; i++)
            edid[i] = src[i];
    }

    return true;
}
