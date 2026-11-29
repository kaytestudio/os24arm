/* drivers/display/fb_blit.c - clipped pixel rectangles on a linear surface */

#include "fb_blit.h"

uint32_t blit_bytes_per_pixel(blit_pixel_format_t fmt)
{
    switch (fmt) {
        case BLIT_FMT_XRGB8888:
        case BLIT_FMT_XBGR8888:
            return 4U;
        case BLIT_FMT_RGB565:
            return 2U;
        default:
            return 0U;
    }
}

uint32_t blit_pack(blit_pixel_format_t fmt, uint32_t rgb)
{
    uint32_t r = (rgb >> 16) & 0xFFU;
    uint32_t g = (rgb >> 8) & 0xFFU;
    uint32_t b = rgb & 0xFFU;

    switch (fmt) {
        case BLIT_FMT_XRGB8888:
            return 0xFF000000U | (r << 16) | (g << 8) | b;
        case BLIT_FMT_XBGR8888:
            return 0xFF000000U | (b << 16) | (g << 8) | r;
        case BLIT_FMT_RGB565:
            return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
        default:
            return 0U;
    }
}

bool blit_clip(blit_rect_px_t r, blit_rect_px_t bounds, blit_rect_px_t *out)
{
    /* Clamp the left edge against the bounds and the right edge against
     * r.x + r.w independently: taking the right edge from the already
     * clamped left would drag the whole rect sideways when the origin
     * was negative. */
    int32_t x0 = (r.x > bounds.x) ? r.x : bounds.x;
    int32_t y0 = (r.y > bounds.y) ? r.y : bounds.y;
    int32_t x1 = r.x + (int32_t)r.w;
    int32_t y1 = r.y + (int32_t)r.h;
    int32_t b_right = bounds.x + (int32_t)bounds.w;
    int32_t b_bottom = bounds.y + (int32_t)bounds.h;

    if (x1 > b_right)
        x1 = b_right;
    if (y1 > b_bottom)
        y1 = b_bottom;
    if (x1 <= x0 || y1 <= y0)
        return false;

    *out = (blit_rect_px_t){ x0, y0, (uint32_t)(x1 - x0), (uint32_t)(y1 - y0) };
    return true;
}

void blit_fill_rect(blit_surface_t *s, blit_rect_px_t r, uint32_t rgb)
{
    if (!s || !s->base_virt)
        return;

    blit_rect_px_t c;
    if (!blit_clip(r, blit_surface_bounds(s), &c))
        return;

    uint8_t *base = (uint8_t *)s->base_virt;

    switch (s->format) {
        case BLIT_FMT_XRGB8888:
        case BLIT_FMT_XBGR8888: {
            uint32_t v = blit_pack(s->format, rgb);
            for (uint32_t row = 0; row < c.h; row++) {
                uint32_t *line = (uint32_t *)(base +
                    (size_t)(c.y + (int32_t)row) * s->stride_bytes);
                for (uint32_t col = 0; col < c.w; col++)
                    line[c.x + (int32_t)col] = v;
            }
            break;
        }
        case BLIT_FMT_RGB565: {
            uint16_t v = (uint16_t)blit_pack(s->format, rgb);
            for (uint32_t row = 0; row < c.h; row++) {
                uint16_t *line = (uint16_t *)(base +
                    (size_t)(c.y + (int32_t)row) * s->stride_bytes);
                for (uint32_t col = 0; col < c.w; col++)
                    line[c.x + (int32_t)col] = v;
            }
            break;
        }
        default:
            break;
    }
}

void blit_copy_rect(blit_surface_t *dst, blit_rect_px_t dstr,
                    const blit_surface_t *src, blit_rect_px_t srcr)
{
    if (!dst || !src || !dst->base_virt || !src->base_virt)
        return;
    if (dst->format != src->format)
        return;

    /* Walk both rects in step: cut off what falls before either surface,
     * then what runs past either, keeping the copy 1:1. */
    int32_t dx = dstr.x, dy = dstr.y;
    int32_t sx = srcr.x, sy = srcr.y;
    int32_t w = (int32_t)((dstr.w < srcr.w) ? dstr.w : srcr.w);
    int32_t h = (int32_t)((dstr.h < srcr.h) ? dstr.h : srcr.h);

    if (dx < 0) { w += dx; sx -= dx; dx = 0; }
    if (dy < 0) { h += dy; sy -= dy; dy = 0; }
    if (sx < 0) { w += sx; dx -= sx; sx = 0; }
    if (sy < 0) { h += sy; dy -= sy; sy = 0; }
    if (w <= 0 || h <= 0)
        return;
    if (dx + w > (int32_t)dst->width_px)  w = (int32_t)dst->width_px - dx;
    if (dy + h > (int32_t)dst->height_px) h = (int32_t)dst->height_px - dy;
    if (sx + w > (int32_t)src->width_px)  w = (int32_t)src->width_px - sx;
    if (sy + h > (int32_t)src->height_px) h = (int32_t)src->height_px - sy;
    if (w <= 0 || h <= 0)
        return;

    uint8_t *dbase = (uint8_t *)dst->base_virt;
    const uint8_t *sbase = (const uint8_t *)src->base_virt;

    for (int32_t row = 0; row < h; row++) {
        uint8_t *dline = dbase + (size_t)(dy + row) * dst->stride_bytes;
        const uint8_t *sline = sbase + (size_t)(sy + row) * src->stride_bytes;
        if (blit_bytes_per_pixel(dst->format) == 4U) {
            const uint32_t *sp = (const uint32_t *)sline + sx;
            uint32_t *dp = (uint32_t *)dline + dx;
            for (int32_t col = 0; col < w; col++)
                dp[col] = sp[col];
        } else {
            const uint16_t *sp = (const uint16_t *)sline + sx;
            uint16_t *dp = (uint16_t *)dline + dx;
            for (int32_t col = 0; col < w; col++)
                dp[col] = sp[col];
        }
    }
}
