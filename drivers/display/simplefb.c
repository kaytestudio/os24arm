/* drivers/display/simplefb.c - device tree "simple-framebuffer" handoff
 *
 * A small flattened-device-tree walker, just enough to find one node and
 * read its properties: structure-block tokens, string-block names, and
 * "reg" interpreted with the parent's #address-cells/#size-cells (cells
 * are inherited unless a node declares its own). All multibyte fields
 * are big-endian and read a byte at a time, so no alignment assumptions.
 */

#include "simplefb.h"

#define FDT_MAGIC       0xD00DFEEDU
#define FDT_BEGIN_NODE  0x00000001U
#define FDT_END_NODE    0x00000002U
#define FDT_PROP        0x00000003U
#define FDT_NOP         0x00000004U
#define FDT_END         0x00000009U
#define FDT_MAX_DEPTH   8U

/* String helpers of our own: the freestanding kernel has them in
 * string.c, but this file is also compiled into the host test harness,
 * where kernel symbols don't exist. */
static size_t str_len_(const char *s)
{
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}

static bool str_eq_(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

/* Is `want` one of the NUL-separated strings in a "compatible" list? */
static bool str_list_has_(const char *list, const char *want)
{
    const char *s = list;
    while (*s) {
        if (str_eq_(s, want))
            return true;
        s += str_len_(s) + 1;
    }
    return false;
}

static uint32_t fdt_get32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

/* A "reg" field made of cells (big-endian u32s); framebuffers fit well
 * inside the low 64 bits even when a cell pair encodes more. */
static display_u64_t fdt_cells_value(const uint8_t *cells, uint32_t n)
{
    display_u64_t v = 0;
    for (uint32_t i = 0; i < n && i < 2U; i++)
        v = (v << 32) | fdt_get32(cells + (size_t)i * 4U);
    return v;
}

static const uint8_t *fdt_align4(const uint8_t *p)
{
    return (const uint8_t *)(((uintptr_t)p + 3U) & ~(uintptr_t)3U);
}

/* What the walker accumulates, plus the matched node's properties.
 * `end` is the DTB's one past its last byte (the header's totalsize):
 * every read below checks against base..end, so a tree that lies about
 * its layout costs the walk, not the kernel. */
typedef struct {
    const uint8_t *base;
    const uint8_t *strings_base;
    const uint8_t *end;
    bool found;
    display_u64_t reg_base, reg_size;
    uint32_t width, height, stride;
    char format[16];
} fdt_walk_t;

static bool fdt_in(const fdt_walk_t *w, const void *p, size_t n)
{
    return (const uint8_t *)p >= w->base &&
           (const uint8_t *)p + n <= w->end;
}

static const char *fdt_string(const fdt_walk_t *w, uint32_t nameoff)
{
    return (const char *)(w->strings_base + nameoff);
}

static void fdt_commit_node(fdt_walk_t *w, const char *compatible,
                            const uint8_t *reg, uint32_t reg_len,
                            uint32_t width, uint32_t height, uint32_t stride,
                            const char *format, uint32_t format_len,
                            uint32_t parent_addr_cells, uint32_t parent_size_cells)
{
    if (w->found || !compatible || !reg || !width || !height || !stride || !format)
        return;
    if (!str_list_has_(compatible, "simple-framebuffer"))
        return;

    /* reg = <address size>, sized by the parent's cell counts. */
    if (parent_addr_cells == 0U || parent_size_cells == 0U ||
        reg_len != (parent_addr_cells + parent_size_cells) * 4U)
        return;

    w->reg_base = fdt_cells_value(reg, parent_addr_cells);
    w->reg_size = fdt_cells_value(reg + (size_t)parent_addr_cells * 4U, parent_size_cells);
    w->width = width;
    w->height = height;
    w->stride = stride;

    /* The property's own length bounds the copy (a format without a
     * NUL must not walk off the DTB). */
    size_t i = 0;
    while (i < format_len && format[i] && i < sizeof(w->format) - 1U) {
        w->format[i] = format[i];
        i++;
    }
    w->format[i] = '\0';
    w->found = true;
}

/* Walk one node: its properties, then its children (each with the cell
 * counts this node declared). Returns the position after the node's
 * FDT_END_NODE, or earlier if a match ended the walk. */
static const uint8_t *fdt_walk_node(fdt_walk_t *w, const uint8_t *p, uint32_t depth,
                                    uint32_t parent_addr_cells, uint32_t parent_size_cells)
{
    if (depth > FDT_MAX_DEPTH)
        return p;

    const char *compatible = 0;
    const uint8_t *reg = 0;
    uint32_t reg_len = 0, width = 0U, height = 0U, stride = 0U, format_len = 0U;
    const char *format = 0;
    uint32_t child_addr = parent_addr_cells, child_size = parent_size_cells;

    for (;;) {
        if (!fdt_in(w, p, 4U))
            return p;
        uint32_t tok = fdt_get32(p);
        p += 4U;

        if (tok == FDT_NOP)
            continue;

        if (tok == FDT_PROP) {
            if (!fdt_in(w, p, 8U))
                return p;
            uint32_t len = fdt_get32(p);
            uint32_t nameoff = fdt_get32(p + 4U);
            p += 8U;
            if (!fdt_in(w, p, len) || !fdt_in(w, fdt_string(w, nameoff), 1U))
                return p;
            const uint8_t *val = p;
            const char *name = fdt_string(w, nameoff);
            p = fdt_align4(p + len);

            if (str_eq_(name, "compatible")) {
                compatible = (const char *)val;
            } else if (str_eq_(name, "reg")) {
                reg = val;
                reg_len = len;
            } else if (str_eq_(name, "width") && len == 4U) {
                width = fdt_get32(val);
            } else if (str_eq_(name, "height") && len == 4U) {
                height = fdt_get32(val);
            } else if (str_eq_(name, "stride") && len == 4U) {
                stride = fdt_get32(val);
            } else if (str_eq_(name, "format")) {
                format = (const char *)val;
                format_len = len;
            } else if (str_eq_(name, "#address-cells") && len == 4U) {
                child_addr = fdt_get32(val);
            } else if (str_eq_(name, "#size-cells") && len == 4U) {
                child_size = fdt_get32(val);
            }
        } else if (tok == FDT_BEGIN_NODE) {
            const uint8_t *n = p;   /* child's name, NUL-terminated, padded */
            if (!fdt_in(w, n, 1U))
                return p;
            while (*n) {
                n++;
                if (!fdt_in(w, n, 1U))
                    return p;
            }
            p = fdt_align4(n + 1U);
            p = fdt_walk_node(w, p, depth + 1U, child_addr, child_size);
            if (w->found)
                return p;
        } else if (tok == FDT_END_NODE) {
            fdt_commit_node(w, compatible, reg, reg_len, width, height,
                            stride, format, format_len,
                            parent_addr_cells, parent_size_cells);
            return p;
        } else if (tok == FDT_END) {
            return p;
        } else {
            /* A token we don't know: hand control back. */
            return p;
        }
    }
}

bool simplefb_from_fdt(const void *fdt, display_mode_t *out, blit_pixel_format_t *fmt)
{
    if (!fdt || !out || !fmt)
        return false;

    const uint8_t *base = (const uint8_t *)fdt;
    /* The caller guarantees the header itself is readable; from here the
     * tree's own totalsize bounds every read. */
    if (fdt_get32(base) != FDT_MAGIC)
        return false;

    fdt_walk_t w;
    w.base = base;
    w.end = base + fdt_get32(base + 4U);           /* totalsize */
    if (w.end < base + 40U)
        return false;
    w.strings_base = base + fdt_get32(base + 12U); /* off_dt_strings */
    if (!fdt_in(&w, w.strings_base, 1U))
        return false;
    w.found = false;
    w.reg_base = 0;
    w.reg_size = 0;
    w.width = 0U;
    w.height = 0U;
    w.stride = 0U;
    w.format[0] = '\0';

    const uint8_t *p = base + fdt_get32(base + 8U); /* off_dt_struct */
    if (!fdt_in(&w, p, 4U) || fdt_get32(p) != FDT_BEGIN_NODE)
        return false;
    p += 4U;
    while (fdt_in(&w, p, 1U) && *p)   /* the root node's name */
        p++;
    if (!fdt_in(&w, p, 1U))
        return false;
    p = fdt_align4(p + 1U);

    /* DT spec defaults when a node declares no cell counts. */
    fdt_walk_node(&w, p, 0U, 2U, 1U);
    if (!w.found)
        return false;

    blit_pixel_format_t f;
    if (str_eq_(w.format, "a8r8g8b8") || str_eq_(w.format, "x8r8g8b8"))
        f = BLIT_FMT_XRGB8888;
    else if (str_eq_(w.format, "a8b8g8r8") || str_eq_(w.format, "x8b8g8r8"))
        f = BLIT_FMT_XBGR8888;
    else if (str_eq_(w.format, "r5g6b5"))
        f = BLIT_FMT_RGB565;
    else
        return false;

    out->width_px = w.width;
    out->height_px = w.height;
    out->stride_bytes = w.stride;
    out->width_mm = 0U;
    out->height_mm = 0U;
    out->framebuffer_addr = w.reg_base;
    *fmt = f;
    return true;
}
