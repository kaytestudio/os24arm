/* drivers/display/fb_glyph.c - 1-bit bitmap glyphs, scaled for HiDPI */

#include "fb_glyph.h"

void fb_glyph_blit(blit_surface_t *s, int32_t x, int32_t y,
                   const uint8_t *bits, uint32_t gw, uint32_t gh,
                   uint32_t row_bytes, uint32_t fg_rgb, uint32_t bg_rgb,
                   bool bg_opaque, uint32_t scale)
{
    if (!s || !s->base_virt || !bits || scale == 0U)
        return;

    for (uint32_t gy = 0; gy < gh; gy++) {
        const uint8_t *row = bits + (size_t)gy * row_bytes;
        uint32_t gx = 0;

        while (gx < gw) {
            uint32_t bit = (row[gx >> 3] >> (7 - (gx & 7))) & 1U;
            if (!bit && !bg_opaque) {
                gx++;
                continue;
            }

            /* Batch the run of same-color pixels into one span fill:
             * a whole glyph row then costs a handful of fills instead of
             * one per pixel. */
            uint32_t run = 1;
            while (gx + run < gw &&
                   ((row[(gx + run) >> 3] >> (7 - ((gx + run) & 7))) & 1U) == bit)
                run++;

            blit_fill_rect(s,
                           (blit_rect_px_t){
                               .x = x + (int32_t)(gx * scale),
                               .y = y + (int32_t)(gy * scale),
                               .w = run * scale,
                               .h = scale
                           },
                           bit ? fg_rgb : bg_rgb);
            gx += run;
        }
    }
}

bool fb_damage_glyph(blit_surface_t *s, int32_t x, int32_t y,
                     const uint8_t *bits, uint32_t gw, uint32_t gh,
                     uint32_t row_bytes, uint32_t fg_rgb, uint32_t bg_rgb,
                     bool bg_opaque, uint32_t scale, fb_damage_t *dmg)
{
    blit_rect_px_t want = { x, y, gw * scale, gh * scale };
    blit_rect_px_t c;

    if (!blit_clip(want, blit_surface_bounds(s), &c))
        return false;

    fb_glyph_blit(s, x, y, bits, gw, gh, row_bytes, fg_rgb, bg_rgb, bg_opaque, scale);
    fb_damage_add_px(dmg, c);
    return true;
}
