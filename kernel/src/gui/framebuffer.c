#include "gui/framebuffer.h"
#include "boot.h"
#include "hidpi_display.h"
#include "edid.h"
#include "fb_blit.h"
#include "fb_glyph.h"
#include "simplefb.h"
#include "kprintf.h"
#include "string.h"

/* Forward declare from virtiofb.c */
extern bool fb_init_driver(void);
extern bool fb_init_driver_mode(const display_mode_t *firmware);
extern bool fb_get_edid(uint8_t out[EDID_BLOCK_SIZE]);
extern void fb_fill_rect(int x, int y, int w, int h, uint32_t color);
extern void fb_clear_screen(uint32_t color);
extern int fb_width(void);
extern int fb_height(void);
extern uint32_t *fb_get_buffer(void);
extern void fb_note_damage(int x, int y, int w, int h);

/* 8x8 Font */
static const uint8_t font_8x8[128][8] = {
    [' '] = {0},
    ['A'] = {0x18, 0x3C, 0x66, 0x7E, 0x66, 0x66, 0x66, 0x00},
    ['B'] = {0x7C, 0x66, 0x66, 0x7C, 0x66, 0x66, 0x7C, 0x00},
    ['C'] = {0x3C, 0x66, 0x60, 0x60, 0x60, 0x66, 0x3C, 0x00},
    ['D'] = {0x78, 0x6C, 0x66, 0x66, 0x66, 0x6C, 0x78, 0x00},
    ['E'] = {0x7E, 0x60, 0x60, 0x7C, 0x60, 0x60, 0x7E, 0x00},
    ['F'] = {0x7E, 0x60, 0x60, 0x7C, 0x60, 0x60, 0x60, 0x00},
    ['G'] = {0x3C, 0x66, 0x60, 0x6E, 0x66, 0x66, 0x3C, 0x00},
    ['H'] = {0x66, 0x66, 0x66, 0x7E, 0x66, 0x66, 0x66, 0x00},
    ['I'] = {0x3C, 0x18, 0x18, 0x18, 0x18, 0x18, 0x3C, 0x00},
    ['M'] = {0x63, 0x77, 0x7F, 0x6B, 0x63, 0x63, 0x63, 0x00},
    ['N'] = {0x66, 0x76, 0x7E, 0x7E, 0x6E, 0x66, 0x66, 0x00},
    ['O'] = {0x3C, 0x66, 0x66, 0x66, 0x66, 0x66, 0x3C, 0x00},
    ['P'] = {0x7C, 0x66, 0x66, 0x7C, 0x60, 0x60, 0x60, 0x00},
    ['R'] = {0x7C, 0x66, 0x66, 0x7C, 0x6C, 0x66, 0x63, 0x00},
    ['S'] = {0x3C, 0x66, 0x60, 0x3C, 0x06, 0x66, 0x3C, 0x00},
    ['T'] = {0x7E, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00},
    ['W'] = {0x63, 0x63, 0x63, 0x6B, 0x7F, 0x77, 0x63, 0x00},
    ['X'] = {0x66, 0x66, 0x3C, 0x18, 0x3C, 0x66, 0x66, 0x00},
    ['Y'] = {0x66, 0x66, 0x66, 0x3C, 0x18, 0x18, 0x18, 0x00},
    ['a'] = {0x00, 0x00, 0x3C, 0x06, 0x3E, 0x66, 0x3E, 0x00},
    ['b'] = {0x60, 0x60, 0x7C, 0x66, 0x66, 0x66, 0x7C, 0x00},
    ['c'] = {0x00, 0x00, 0x3C, 0x60, 0x60, 0x60, 0x3C, 0x00},
    ['d'] = {0x06, 0x06, 0x3E, 0x66, 0x66, 0x66, 0x3E, 0x00},
    ['e'] = {0x00, 0x00, 0x3C, 0x66, 0x7E, 0x60, 0x3C, 0x00},
    ['h'] = {0x60, 0x60, 0x7C, 0x66, 0x66, 0x66, 0x66, 0x00},
    ['i'] = {0x18, 0x00, 0x38, 0x18, 0x18, 0x18, 0x3C, 0x00},
    ['k'] = {0x60, 0x60, 0x66, 0x6C, 0x78, 0x6C, 0x66, 0x00},
    ['l'] = {0x38, 0x18, 0x18, 0x18, 0x18, 0x18, 0x3C, 0x00},
    ['m'] = {0x00, 0x00, 0x66, 0x7F, 0x7F, 0x6B, 0x63, 0x00},
    ['n'] = {0x00, 0x00, 0x7C, 0x66, 0x66, 0x66, 0x66, 0x00},
    ['o'] = {0x00, 0x00, 0x3C, 0x66, 0x66, 0x66, 0x3C, 0x00},
    ['p'] = {0x00, 0x00, 0x7C, 0x66, 0x66, 0x7C, 0x60, 0x60},
    ['r'] = {0x00, 0x00, 0x7C, 0x66, 0x60, 0x60, 0x60, 0x00},
    ['s'] = {0x00, 0x00, 0x3E, 0x60, 0x3C, 0x06, 0x7C, 0x00},
    ['t'] = {0x18, 0x18, 0x7E, 0x18, 0x18, 0x18, 0x0E, 0x00},
    ['u'] = {0x00, 0x00, 0x66, 0x66, 0x66, 0x66, 0x3E, 0x00},
    ['v'] = {0x00, 0x00, 0x66, 0x66, 0x66, 0x3C, 0x18, 0x00},
    ['w'] = {0x00, 0x00, 0x63, 0x6B, 0x7F, 0x3E, 0x36, 0x00},
    ['y'] = {0x00, 0x00, 0x66, 0x66, 0x3E, 0x06, 0x3C, 0x00},
    ['0'] = {0x3C, 0x66, 0x6E, 0x76, 0x66, 0x66, 0x3C, 0x00},
    ['1'] = {0x18, 0x38, 0x18, 0x18, 0x18, 0x18, 0x7E, 0x00},
    ['2'] = {0x3C, 0x66, 0x06, 0x0C, 0x18, 0x30, 0x7E, 0x00},
    ['3'] = {0x3C, 0x66, 0x06, 0x1C, 0x06, 0x66, 0x3C, 0x00},
    ['4'] = {0x0C, 0x1C, 0x3C, 0x6C, 0x7E, 0x0C, 0x0C, 0x00},
    ['5'] = {0x7E, 0x60, 0x7C, 0x06, 0x06, 0x66, 0x3C, 0x00},
    ['6'] = {0x3C, 0x60, 0x60, 0x7C, 0x66, 0x66, 0x3C, 0x00},
    ['7'] = {0x7E, 0x06, 0x0C, 0x18, 0x30, 0x30, 0x30, 0x00},
    ['8'] = {0x3C, 0x66, 0x66, 0x3C, 0x66, 0x66, 0x3C, 0x00},
    ['9'] = {0x3C, 0x66, 0x66, 0x3E, 0x06, 0x0C, 0x38, 0x00},
    [':'] = {0x00, 0x18, 0x18, 0x00, 0x18, 0x18, 0x00, 0x00},
    ['-'] = {0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x00},
    ['.'] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x00},
    [','] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x30},
};

/* The HiDPI scale the GUI primitives draw at, and the requested override
 * (0 = follow the metrics; set before fb_init). */
static uint32_t gui_scale_request;
static uint32_t gui_scale = 1;

/* A firmware framebuffer from the boot DTB (simple-framebuffer node),
 * recorded at fb_init; see fb_firmware_framebuffer. */
static display_mode_t g_fw_fb_mode;
static bool g_fw_fb_valid;

/* What DISPLAY reports (kernel/src/main.c): where the HiDPI metrics
 * came from, set at fb_init - including the fallback, which is why the
 * early-return path sets it too. */
static hidpi_source_t g_mm_source = HIDPI_SOURCE_96DPI_FALLBACK;

const char *fb_dpi_source(void)
{
    return g_mm_source == HIDPI_SOURCE_EDID ? "EDID" :
           g_mm_source == HIDPI_SOURCE_MODE_MM ? "mode" : "96 DPI fallback";
}

/* The display a UEFI stub set up before us, if there was one: geometry
 * and pixel format from the boot DTB's simple-framebuffer node. Not
 * adopted as the scanout yet (virtio-gpu/ramfb own the display here);
 * whoever adopts it reads the mode from here instead of re-walking the
 * tree. */
bool fb_firmware_framebuffer(display_mode_t *out)
{
    if (!g_fw_fb_valid || !out)
        return false;
    *out = g_fw_fb_mode;
    return true;
}

void fb_set_gui_scale(uint32_t scale)
{
    gui_scale_request = scale;
}

uint32_t fb_gui_scale(void)
{
    return gui_scale;
}

int fb_get_width_logical(void)
{
    return fb_get_width() / (int)gui_scale;
}

int fb_get_height_logical(void)
{
    return fb_get_height() / (int)gui_scale;
}

/* The drawing buffer (virtiofb's back buffer) as a surface for the
 * display driver's blitter (drivers/display/fb_blit.h). Every GUI
 * primitive below draws through it: coordinates arrive in logical
 * pixels and leave as scale-times-larger physical ones. */
static bool gui_surface(blit_surface_t *s)
{
    s->base_virt = fb_get_buffer();
    s->width_px = (uint32_t)fb_get_width();
    s->height_px = (uint32_t)fb_get_height();
    s->stride_bytes = s->width_px * 4U;
    s->format = BLIT_FMT_XRGB8888;
    return s->base_virt != 0 && s->width_px > 0U && s->height_px > 0U;
}

void fb_init(void)
{
    /* The firmware handoff (drivers/display/simplefb.h): the boot DTB
     * carries a simple-framebuffer node when a UEFI stub set a display
     * up before us. Adoptable when its format is one the GUI can draw
     * (XRGB8888): the driver then uses the firmware's buffer as the
     * front buffer, under the firmware's own scanout - no buffer of
     * ours, no device programming. Otherwise virtio-gpu/ramfb bring
     * their own display up as before. */
    blit_pixel_format_t fw_fmt;
    g_fw_fb_valid = boot_dtb_addr != 0 &&
        simplefb_from_fdt((const void *)boot_dtb_addr, &g_fw_fb_mode, &fw_fmt);
    if (g_fw_fb_valid)
        kprintf("[FB] firmware framebuffer from DT: %ux%u fmt %u addr %p stride %u\r\n",
                g_fw_fb_mode.width_px, g_fw_fb_mode.height_px,
                (unsigned)fw_fmt, (void *)(unsigned long)g_fw_fb_mode.framebuffer_addr,
                g_fw_fb_mode.stride_bytes);

    bool adopt = g_fw_fb_valid && fw_fmt == BLIT_FMT_XRGB8888;
    fb_init_driver_mode(adopt ? &g_fw_fb_mode : (const display_mode_t *)0);
    kprintf("[FB] Framebuffer initialized: %dx%d\r\n", fb_get_width(), fb_get_height());

    /* The display driver's HiDPI metrics (drivers/display): the panel's
     * size comes from the display's EDID (virtio-gpu's GET_EDID, sized
     * and checksummed inside hidpi_metrics_for_display); without one
     * (ramfb, old QEMU) the 96 DPI fallback applies and the scale lands
     * on 1. GUI <n> pins the scale instead (fb_set_gui_scale before
     * fb_init). */
    display_mode_t mode = { 0 };
    hidpi_metrics_t metrics;
    mode.width_px = (uint32_t)fb_get_width();
    mode.height_px = (uint32_t)fb_get_height();
    mode.stride_bytes = mode.width_px * 4U;

    uint8_t edid[EDID_BLOCK_SIZE];
    hidpi_source_t mm_source;
    if (!hidpi_metrics_for_display(&mode, fb_get_edid(edid) ? edid : NULL,
                                   &metrics, &mm_source)) {
        gui_scale = 1U;
        g_mm_source = HIDPI_SOURCE_96DPI_FALLBACK;
        kprintf("[FB] HiDPI: no usable mode, scale x1\r\n");
        return;
    }
    g_mm_source = mm_source;

    gui_scale = metrics.integer_scale;
    if (gui_scale_request) {
        gui_scale = gui_scale_request;
        if (gui_scale > FB_GUI_SCALE_MAX)
            gui_scale = FB_GUI_SCALE_MAX;
    }
    if (gui_scale < 1U)
        gui_scale = 1U;

    kprintf("[FB] HiDPI: scale x%u (from %s), logical %dx%d\r\n",
            gui_scale,
            mm_source == HIDPI_SOURCE_EDID ? "EDID" :
            mm_source == HIDPI_SOURCE_MODE_MM ? "mode" : "96 DPI fallback",
            fb_get_width_logical(), fb_get_height_logical());
}

void fb_clear(fb_color_t color)
{
    fb_clear_screen(color);
}

void fb_putpixel(int x, int y, fb_color_t color)
{
    blit_surface_t s;
    if (!gui_surface(&s))
        return;
    /* One logical pixel is a scale x scale block, bounded by the same
     * edge rounding as rects (blit_logical_to_px). */
    blit_rect_px_t r = blit_logical_to_px(
        (blit_rect_logical_t){ (double)x, (double)y, 1.0, 1.0 }, (double)gui_scale);
    blit_fill_rect(&s, r, color);
    fb_note_damage(r.x, r.y, (int32_t)r.w, (int32_t)r.h);
}

void fb_fillrect(const fb_rect_t *rect, fb_color_t color)
{
    blit_surface_t s;
    if (!gui_surface(&s) || !rect || rect->width <= 0 || rect->height <= 0)
        return;
    blit_rect_px_t r = blit_logical_to_px(
        (blit_rect_logical_t){ (double)rect->x, (double)rect->y,
                               (double)rect->width, (double)rect->height },
        (double)gui_scale);
    blit_fill_rect(&s, r, color);
    fb_note_damage(r.x, r.y, (int32_t)r.w, (int32_t)r.h);
}

/* A client surface's buffer (tight w x h XRGB) onto the screen at a
 * logical position, in one blit: the compositor's per-surface copy
 * (gui/wayland.c), instead of a putpixel per pixel. */
void fb_blitsurface(const fb_color_t *pixels, int src_w, int src_h,
                    int dst_x, int dst_y)
{
    blit_surface_t s;
    if (!gui_surface(&s) || !pixels || src_w <= 0 || src_h <= 0)
        return;

    blit_surface_t src = { (void *)pixels, (uint32_t)src_w, (uint32_t)src_h,
                           (uint32_t)src_w * 4U, BLIT_FMT_XRGB8888 };
    blit_rect_px_t d = blit_logical_to_px(
        (blit_rect_logical_t){ (double)dst_x, (double)dst_y,
                               (double)src_w, (double)src_h },
        (double)gui_scale);
    blit_copy_rect(&s, d, &src, (blit_rect_px_t){ 0, 0, (uint32_t)src_w, (uint32_t)src_h });
    fb_note_damage(d.x, d.y, (int32_t)d.w, (int32_t)d.h);
}

/**
 * @brief Look up the 8x8 glyph bitmap for a character
 *
 * Exposed so client-side code can render text into its own off-screen
 * buffer (e.g. a Wayland-style surface) without duplicating the font table.
 */
const uint8_t *fb_get_glyph(char c)
{
    unsigned char idx = (unsigned char)c;
    if (idx >= 128) idx = ' ';
    return font_8x8[idx];
}

void fb_drawstring(int x, int y, const char *str, fb_color_t fg, fb_color_t bg)
{
    blit_surface_t s;
    if (!gui_surface(&s))
        return;

    /* Each 8x8 cell scales whole (integer scale: exact, no seams), the
     * cell background painted so text on a panel replaces it. Runs of
     * same-color bits batch into one fill per span, not one per pixel. */
    int cx = x;
    const char *start = str;
    while (*str) {
        const uint8_t *glyph = font_8x8[(unsigned char)*str];
        fb_glyph_blit(&s, cx * (int)gui_scale, y * (int)gui_scale,
                      glyph, 8, 8, 1, fg, bg, true, gui_scale);
        cx += 8;
        str++;
    }
    /* The string's whole cell run as one damage rect. */
    if (str != start)
        fb_note_damage(x * (int)gui_scale, y * (int)gui_scale,
                       (int)((cx - x) * gui_scale), (int)(8 * gui_scale));
}

void fb_draw_button(const fb_rect_t *rect, const char *text, bool pressed)
{
    /* Button background */
    fb_color_t bg_color = pressed ? FB_COLOR(160, 160, 160) : FB_COLOR(192, 192, 192);
    fb_fillrect(rect, bg_color);

    /* Border */
    fb_color_t light = FB_COLOR(255, 255, 255);
    fb_color_t dark = FB_COLOR(64, 64, 64);

    /* Top and left - light when not pressed, dark when pressed */
    fb_color_t top_left = pressed ? dark : light;
    fb_color_t bottom_right = pressed ? light : dark;

    /* Draw borders (one logical pixel thick, so they thicken with the
     * scale like everything else) */
    for (int i = 0; i < rect->width; i++) {
        fb_putpixel(rect->x + i, rect->y, top_left);
        fb_putpixel(rect->x + i, rect->y + rect->height - 1, bottom_right);
    }
    for (int i = 0; i < rect->height; i++) {
        fb_putpixel(rect->x, rect->y + i, top_left);
        fb_putpixel(rect->x + rect->width - 1, rect->y + i, bottom_right);
    }

    /* Center text */
    int text_len = 0;
    while (text[text_len]) text_len++;
    int text_x = rect->x + (rect->width - text_len * 8) / 2;
    int text_y = rect->y + (rect->height - 8) / 2;

    fb_drawstring(text_x, text_y, text, WPS_TEXT_BLACK, bg_color);
}

void fb_draw_titlebar(const fb_rect_t *rect, const char *title, bool active)
{
    /* Title bar background */
    fb_color_t bg_color = active ? WPS_TITLEBAR_ACTIVE : FB_COLOR(128, 128, 128);
    fb_fillrect(rect, bg_color);

    /* Draw title text */
    fb_drawstring(rect->x + 8, rect->y + 8, title, WPS_TEXT_WHITE, bg_color);
}

int fb_get_width(void)
{
    return fb_width();
}

int fb_get_height(void)
{
    return fb_height();
}
