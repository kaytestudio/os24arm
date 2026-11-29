/* drivers/display/fb_glyph.h - 1-bit bitmap glyphs, scaled for HiDPI
 *
 * Glyphs arrive as 1-bit rows, MSB leftmost, like the kernel's 8x8 font
 * (kernel/src/gui/framebuffer.c). fb_glyph_blit stretches each set bit
 * into a scale x scale block; that covers integer_scale exactly, and for
 * fractional scales the caller rounds the target rect with
 * blit_logical_to_px first.
 */

#ifndef DRIVERS_DISPLAY_FB_GLYPH_H
#define DRIVERS_DISPLAY_FB_GLYPH_H

#include "fb_damage.h"

/* Draw one glyph at (x, y) on the surface, clipped. row_bytes is the
 * stride between glyph rows (a 128-glyph font hands one glyph's rows).
 * With bg_opaque the glyph's cell is filled too, so text on a colored
 * panel doesn't leave the old pixels showing through. */
void fb_glyph_blit(blit_surface_t *s, int32_t x, int32_t y,
                   const uint8_t *bits, uint32_t gw, uint32_t gh,
                   uint32_t row_bytes, uint32_t fg_rgb, uint32_t bg_rgb,
                   bool bg_opaque, uint32_t scale);

/* Same, merging what was drawn into the damage accumulator. */
bool fb_damage_glyph(blit_surface_t *s, int32_t x, int32_t y,
                     const uint8_t *bits, uint32_t gw, uint32_t gh,
                     uint32_t row_bytes, uint32_t fg_rgb, uint32_t bg_rgb,
                     bool bg_opaque, uint32_t scale, fb_damage_t *dmg);

#endif /* DRIVERS_DISPLAY_FB_GLYPH_H */
