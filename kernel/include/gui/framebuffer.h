/**
 * @file framebuffer.h
 * @brief The framebuffer the in-kernel GUI draws on
 */

#ifndef FRAMEBUFFER_H
#define FRAMEBUFFER_H

#include "types.h"
#include "hidpi_display.h"   /* display_mode_t (fb_firmware_framebuffer) */

#define FB_WIDTH    1024
#define FB_HEIGHT   768
#define FB_BPP      32

typedef uint32_t fb_color_t;

#define FB_COLOR(r, g, b) (0xFF000000 | ((r) << 16) | ((g) << 8) | (b))

/* OS/2 colors */
#define WPS_DESKTOP_BG      FB_COLOR(0, 85, 127)
#define WPS_WINDOW_BG       FB_COLOR(192, 192, 192)
#define WPS_TITLEBAR_ACTIVE FB_COLOR(0, 0, 128)
#define WPS_TEXT_WHITE      FB_COLOR(255, 255, 255)
#define WPS_TEXT_BLACK      FB_COLOR(0, 0, 0)

typedef struct { int x, y, width, height; } fb_rect_t;
typedef struct { int x, y; } fb_point_t;

void fb_init(void);
void fb_clear(fb_color_t color);
void fb_putpixel(int x, int y, fb_color_t color);
void fb_fillrect(const fb_rect_t *rect, fb_color_t color);
void fb_drawstring(int x, int y, const char *str, fb_color_t fg, fb_color_t bg);
const uint8_t *fb_get_glyph(char c);
void fb_draw_button(const fb_rect_t *rect, const char *text, bool pressed);
void fb_draw_titlebar(const fb_rect_t *rect, const char *title, bool active);
int fb_get_width(void);
int fb_get_height(void);

/* HiDPI: the GUI primitives draw in logical (scale-1) coordinates and
 * convert to pixels through the display driver (drivers/display). The
 * scale comes from the computed metrics at fb_init (96 DPI fallback: 1),
 * or from fb_set_gui_scale when the GUI command passes one; 1..8. */
#define FB_GUI_SCALE_MAX 8
void     fb_set_gui_scale(uint32_t scale);   /* 0 = follow the metrics */
uint32_t fb_gui_scale(void);
/* The screen in logical coordinates - what window positions are in. */
int fb_get_width_logical(void);
int fb_get_height_logical(void);

/* A client surface's buffer (tight src_w x src_h XRGB) onto the screen
 * at a logical position, in one blit. What everything drew since the
 * last fb_present is what gets copied to the display then, so draw
 * freely between presents. */
void fb_blitsurface(const fb_color_t *pixels, int src_w, int src_h,
                    int dst_x, int dst_y);

/* The display a UEFI stub set up before the kernel (the boot DTB's
 * simple-framebuffer node), if there was one: fill the mode from it and
 * return true. Recorded at fb_init (boot.h's DTB pointer);
 * fb_firmware_framebuffer hands the mode to whoever adopts it as a
 * scanout. */
bool fb_firmware_framebuffer(display_mode_t *out);

/* The display IS the firmware's buffer under the firmware's own scanout
 * (that handoff, adopted): a real display with no device of ours behind
 * it - the desktop may start on it, resize/flush are no-ops. */
bool fb_adopted(void);

/* Where the HiDPI metrics' size came from at fb_init: "EDID", "mode",
 * or "96 DPI fallback" - what DISPLAY reports. */
const char *fb_dpi_source(void);

/* The display's geometry as the driver runs it (what /dev/fb0 maps). */
void fb_get_info(int *width, int *height, int *bpp);


/* Copy the back buffer (what fb_set_pixel, fb_fill_rect, ... draw into)
 * to the front buffer, the one the display shows (virtio-gpu or ramfb). */
void fb_present(void);

#endif
