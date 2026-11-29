/* drivers/display/fb_blit.h - clipped pixel rectangles on a linear surface
 *
 * The blitter side of the display driver: fills and copies on a linear
 * framebuffer in XRGB8888, XBGR8888 or RGB565, with all rectangles clipped
 * to the surface. Callers that track damage wrap these with the helpers
 * in fb_damage.h; blit_logical_to_px turns scaled UI coordinates into the
 * pixel rectangles the blitter works on.
 */

#ifndef DRIVERS_DISPLAY_FB_BLIT_H
#define DRIVERS_DISPLAY_FB_BLIT_H

#include "types.h"

typedef enum {
    BLIT_FMT_XRGB8888 = 0,  /* little-endian u32 0x00RRGGBB, alpha ignored */
    BLIT_FMT_XBGR8888 = 1,  /* same layout, R and B swapped (UEFI's BGR modes) */
    BLIT_FMT_RGB565   = 2
} blit_pixel_format_t;

typedef struct {
    void *base_virt;
    uint32_t width_px, height_px, stride_bytes;
    blit_pixel_format_t format;
} blit_surface_t;

/* Pixel-space rects have signed origins: clipping can push them negative,
 * and the caller may want to know how much was cut. */
typedef struct { int32_t x, y; uint32_t w, h; } blit_rect_px_t;

/* UI coordinates, in scale-1 pixels (hidpi_display.h computes the scale). */
typedef struct { double x, y, w, h; } blit_rect_logical_t;

/* Bytes per pixel, 0 for a format the blitter doesn't know. */
uint32_t blit_bytes_per_pixel(blit_pixel_format_t fmt);

/* 0xRRGGBB in, surface format out. RGB565 keeps only the top bits of
 * each channel (0x112233 -> 0x1106). */
uint32_t blit_pack(blit_pixel_format_t fmt, uint32_t rgb);

/* The whole surface as a rect, for clipping. */
static inline blit_rect_px_t blit_surface_bounds(const blit_surface_t *s)
{
    return (blit_rect_px_t){ 0, 0, s->width_px, s->height_px };
}

/* Intersect r with bounds; false, and *out untouched, when empty. */
bool blit_clip(blit_rect_px_t r, blit_rect_px_t bounds, blit_rect_px_t *out);

/* Round each rectangle edge (x0 and x0 + w) rather than the width alone:
 * adjacent logical panels then share the same rounded boundary pixel, so
 * fractional scales (1.25x, 1.5x) produce no 1-pixel gaps or overlaps
 * between tiles. */
static inline blit_rect_px_t blit_logical_to_px(blit_rect_logical_t l, double scale)
{
    if (scale <= 0.0)
        scale = 1.0;
    int32_t x0 = (int32_t)(l.x * scale + (l.x >= 0.0 ? 0.5 : -0.5));
    int32_t y0 = (int32_t)(l.y * scale + (l.y >= 0.0 ? 0.5 : -0.5));
    int32_t x1 = (int32_t)((l.x + l.w) * scale + 0.5);
    int32_t y1 = (int32_t)((l.y + l.h) * scale + 0.5);
    return (blit_rect_px_t){
        .x = x0, .y = y0,
        .w = (x1 > x0) ? (uint32_t)(x1 - x0) : 0U,
        .h = (y1 > y0) ? (uint32_t)(y1 - y0) : 0U
    };
}

/* Fill with a 0xRRGGBB color, clipped to the surface. Strides from the
 * firmware handoff are multiples of the pixel size, so row starts stay
 * aligned for the format's stores. */
void blit_fill_rect(blit_surface_t *s, blit_rect_px_t r, uint32_t rgb);

/* Copy between two surfaces of the same format, content-aligned: srcr's
 * top-left lands on dstr's top-left, and what falls outside either
 * surface is cut. */
void blit_copy_rect(blit_surface_t *dst, blit_rect_px_t dstr,
                    const blit_surface_t *src, blit_rect_px_t srcr);

#endif /* DRIVERS_DISPLAY_FB_BLIT_H */
