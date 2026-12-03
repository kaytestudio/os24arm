/* The GUI command's "Screen" window (kernel/src/main.c): a test pattern
 * drawn into its own surface buffer, with the display's size. */

#include "gui/framebuffer.h"
#include "gui/wayland.h"

static char *itoa_dec(int value, char *out)
{
    if (value == 0) {
        out[0] = '0';
        out[1] = '\0';
        return out;
    }

    char tmp[12];
    int i = 0;
    while (value > 0 && i < (int)sizeof(tmp)) {
        tmp[i++] = (char)('0' + (value % 10));
        value /= 10;
    }

    int j = 0;
    while (i > 0) {
        out[j++] = tmp[--i];
    }
    out[j] = '\0';
    return out;
}

/**
 * @brief Render live framebuffer test-pattern content into a surface
 *
 * Client-side rendering: draws into the surface's own buffer via wl_buf_*
 * (local coordinates, 0,0 = this surface's own top-left corner) - an RGB
 * gradient, primary-color stripes, and the live resolution - to
 * demonstrate a window backed by real pixel content the compositor then
 * blits onto the output, rather than a flat background fill.
 */
void draw_framebuffer_content(wl_surface_t *surface, fb_rect_t damage)
{
    (void)damage;

    int width = surface->width;
    int height = surface->height;

    /* Horizontal RGB gradient bar */
    int bar_h = 32;
    if (bar_h > height) bar_h = height;
    for (int dx = 0; dx < width; dx++) {
        uint8_t level = (uint8_t)((dx * 255) / (width > 1 ? width - 1 : 1));
        fb_color_t color = FB_COLOR(level, 255 - level, 128);
        wl_buf_fillrect(surface, dx, 0, 1, bar_h, color);
    }

    /* Primary-color stripes */
    int stripe_y = bar_h + 8;
    int stripe_h = 24;
    if (stripe_y + stripe_h <= height) {
        int stripe_w = width / 3;
        wl_buf_fillrect(surface, 0, stripe_y, stripe_w, stripe_h, FB_COLOR(255, 0, 0));
        wl_buf_fillrect(surface, stripe_w, stripe_y, stripe_w, stripe_h, FB_COLOR(0, 255, 0));
        wl_buf_fillrect(surface, 2 * stripe_w, stripe_y, width - 2 * stripe_w, stripe_h, FB_COLOR(0, 0, 255));
    }

    /* Live resolution readout */
    int text_y = stripe_y + stripe_h + 12;
    if (text_y + 8 <= height) {
        char w_str[12], h_str[12];
        itoa_dec(fb_get_width(), w_str);
        itoa_dec(fb_get_height(), h_str);

        char line[32];
        int p = 0;
        for (int i = 0; w_str[i]; i++) line[p++] = w_str[i];
        line[p++] = 'x';
        for (int i = 0; h_str[i]; i++) line[p++] = h_str[i];
        line[p] = '\0';

        wl_buf_drawstring(surface, 8, text_y, line, WPS_TEXT_BLACK, WPS_WINDOW_BG);
        wl_buf_drawstring(surface, 8, text_y + 16, "Test Pattern", WPS_TEXT_BLACK, WPS_WINDOW_BG);
    }
}
