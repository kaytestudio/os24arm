/* drivers/display/fb_damage.h - dirty-region tracking
 *
 * Everything drawn between two frame flips accumulates into one bounding
 * box; the flip (or the transfer to the display) then covers exactly the
 * area that changed. The accumulator is two fields on the stack, no heap.
 */

#ifndef DRIVERS_DISPLAY_FB_DAMAGE_H
#define DRIVERS_DISPLAY_FB_DAMAGE_H

#include "fb_blit.h"

typedef struct { bool dirty; blit_rect_px_t bounds; } fb_damage_t;

static inline void fb_damage_add_px(fb_damage_t *dmg, blit_rect_px_t r)
{
    if (!dmg || r.w == 0U || r.h == 0U)
        return;
    if (!dmg->dirty) {
        dmg->bounds = r;
        dmg->dirty = true;
        return;
    }
    int32_t x0 = (dmg->bounds.x < r.x) ? dmg->bounds.x : r.x;
    int32_t y0 = (dmg->bounds.y < r.y) ? dmg->bounds.y : r.y;
    int32_t x1 = ((dmg->bounds.x + (int32_t)dmg->bounds.w) > (r.x + (int32_t)r.w))
                 ? (dmg->bounds.x + (int32_t)dmg->bounds.w) : (r.x + (int32_t)r.w);
    int32_t y1 = ((dmg->bounds.y + (int32_t)dmg->bounds.h) > (r.y + (int32_t)r.h))
                 ? (dmg->bounds.y + (int32_t)dmg->bounds.h) : (r.y + (int32_t)r.h);
    dmg->bounds = (blit_rect_px_t){ x0, y0, (uint32_t)(x1 - x0), (uint32_t)(y1 - y0) };
}

/* Start a new frame's accumulation. */
static inline void fb_damage_reset(fb_damage_t *dmg)
{
    if (dmg) {
        dmg->dirty = false;
        dmg->bounds = (blit_rect_px_t){ 0, 0, 0, 0 };
    }
}

/* Intersect a rect with what has accumulated; false when nothing overlaps
 * (an undamaged area needs no redraw). */
static inline bool fb_damage_clip(const fb_damage_t *dmg, blit_rect_px_t r,
                                  blit_rect_px_t *out)
{
    if (!dmg || !dmg->dirty)
        return false;
    return blit_clip(r, dmg->bounds, out);
}

/* Draw-and-accumulate wrappers: clip, draw, then merge the drawn bounds.
 * False when the rect fell outside the surface (nothing was drawn). */
static inline bool fb_damage_fill_rect(blit_surface_t *s, blit_rect_px_t r,
                                       uint32_t rgb, fb_damage_t *dmg)
{
    blit_rect_px_t c;
    if (!blit_clip(r, blit_surface_bounds(s), &c))
        return false;
    blit_fill_rect(s, c, rgb);
    fb_damage_add_px(dmg, c);
    return true;
}

static inline bool fb_damage_copy_rect(blit_surface_t *dst, blit_rect_px_t dstr,
                                       const blit_surface_t *src, blit_rect_px_t srcr,
                                       fb_damage_t *dmg)
{
    /* blit_copy_rect clips against both surfaces; the merged damage only
     * needs the destination side, which is what fills the display. */
    int32_t w = (int32_t)((dstr.w < srcr.w) ? dstr.w : srcr.w);
    int32_t h = (int32_t)((dstr.h < srcr.h) ? dstr.h : srcr.h);
    blit_rect_px_t want = { dstr.x, dstr.y, (uint32_t)w, (uint32_t)h };
    blit_rect_px_t c;
    if (!blit_clip(want, blit_surface_bounds(dst), &c))
        return false;
    blit_copy_rect(dst, dstr, src, srcr);
    fb_damage_add_px(dmg, c);
    return true;
}

/* Copy the accumulated damaged area from src (a back buffer) to dst (the
 * buffer the display scans out), then reset the accumulator. Callers that
 * draw straight into the scanned-out buffer don't need this; it pays off
 * once the front buffer lives somewhere the CPU writes are expensive on
 * (uncached, or a device the firmware must be told about). False when
 * nothing accumulated, in which case no copy happens. */
bool fb_damage_flush(blit_surface_t *dst, const blit_surface_t *src, fb_damage_t *dmg);

#endif /* DRIVERS_DISPLAY_FB_DAMAGE_H */
