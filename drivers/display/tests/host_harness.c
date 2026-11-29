/*
 * Unit tests for drivers/display on the build machine (host compiler, not
 * the cross compiler). Not part of the kernel build: scripts/
 * test_display_driver.sh compiles this with the driver's own sources.
 *
 * Covers the bring-up checks that need no hardware (docs/display-driver.md):
 * HiDPI metric math and the 96 DPI fallback, EDID base/CTA-861 parsing,
 * the DDC bit-bang against a simulated open-drain bus (with an E-DDC
 * segment register), the GOP and device-tree handoffs, blitter clipping
 * and packing, fractional-scale seams, damage tracking and glyphs.
 *
 * Exits 0 and prints ALL PASSED on success.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hidpi_display.h"
#include "edid.h"
#include "fb_blit.h"
#include "fb_damage.h"
#include "fb_glyph.h"
#include "gop_hook.h"
#include "simplefb.h"
#if defined(__aarch64__)
#include "arm64_fb_mmu.h"
#endif

static int failures;

#define CHECK(cond) do { \
    if (!(cond)) { \
        failures++; \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    } \
} while (0)

#define CHECK_DBL(got, want, eps) do { \
    double g_ = (got), w_ = (want); \
    if (g_ < w_ - (eps) || g_ > w_ + (eps)) { \
        failures++; \
        printf("FAIL %s:%d: %s = %f, want %f\n", __FILE__, __LINE__, #got, g_, w_); \
    } \
} while (0)

/* ------------------------------------------------------------------ */
/* HiDPI metrics                                                       */

static void test_hidpi_metrics(void)
{
    /* A 1600x900 panel 276x155 mm: about 147 DPI, scale snaps to 1.5. */
    display_mode_t mode = { 1600, 900, 6400, 276, 155, 0 };
    hidpi_metrics_t m;

    CHECK(hidpi_compute_metrics(&mode, &m));
    CHECK_DBL(m.dpi_x, 147.246, 0.01);
    CHECK_DBL(m.dpi_y, 147.484, 0.01);
    CHECK(m.fractional_scale == 1.5);
    CHECK(m.integer_scale == 2);
    CHECK(m.logical_width == 1066);   /* 1600 / 1.5, truncated */
    CHECK(m.logical_height == 600);

    /* Below the baseline the scale clamps to 1.0, never shrinks. */
    display_mode_t small = { 1024, 768, 4096, 320, 240, 0 };
    CHECK(hidpi_compute_metrics(&small, &m));
    CHECK(m.fractional_scale == 1.0);
    CHECK(m.integer_scale == 1);
    CHECK(m.logical_width == 1024 && m.logical_height == 768);

    /* Rejections: missing pointers, zero pixel or mm sizes. */
    CHECK(!hidpi_compute_metrics(0, &m));
    CHECK(!hidpi_compute_metrics(&mode, 0));
    display_mode_t bad = mode;
    bad.width_mm = 0;
    CHECK(!hidpi_compute_metrics(&bad, &m));
    bad.width_mm = 276;
    bad.width_px = 0;
    CHECK(!hidpi_compute_metrics(&bad, &m));
}

static void test_hidpi_96dpi_fallback(void)
{
    display_mode_t mode = { 1024, 768, 4096, 0, 0, 0 };
    hidpi_metrics_t m;

    hidpi_96dpi_fallback(&mode);
    CHECK(mode.width_mm == 271);     /* 1024 * 25.4 / 96, rounded */
    CHECK(mode.height_mm == 203);
    CHECK(hidpi_compute_metrics(&mode, &m));
    CHECK_DBL(m.dpi_x, 96.0, 0.1);
    CHECK(m.fractional_scale == 1.0);
    CHECK(m.integer_scale == 1);
    CHECK(m.logical_width == 1024 && m.logical_height == 768);
}

/* ------------------------------------------------------------------ */
/* EDID blocks                                                         */

/* Sum of the first 127 bytes, then byte 127 so the whole block is 0. */
static void edid_block_finish(uint8_t *b)
{
    uint8_t sum = 0;
    for (int i = 0; i < 127; i++)
        sum = (uint8_t)(sum + b[i]);
    b[127] = (uint8_t)(-sum);
}

/* Base block: header, PNP "KAY", product 0x1234, screen 53x30 cm, and a
 * preferred DTD of 1920x1080 @ 148.5 MHz on a 527x296 mm panel. */
static void make_test_edid(uint8_t *b)
{
    memset(b, 0, EDID_BLOCK_SIZE);
    b[0] = 0x00; b[1] = 0xFF; b[2] = 0xFF; b[3] = 0xFF;
    b[4] = 0xFF; b[5] = 0xFF; b[6] = 0xFF; b[7] = 0x00;
    /* "KAY": K=11, A=1, Y=25 -> b8 = (11<<2) | (1>>3), b9 = ((1&7)<<5) | 25 */
    b[8] = 0x2C; b[9] = 0x39;
    b[10] = 0x34; b[11] = 0x12;      /* product 0x1234, little-endian */
    b[0x15] = 53; b[0x16] = 30;      /* screen size in cm */

    b[0x36] = 0x02; b[0x37] = 0x3A;  /* pixel clock 14850 * 10 kHz */
    b[0x38] = 0x80;                  /* hactive low byte (1920) */
    b[0x3A] = 0x70;                  /* hactive high nibble (7) */
    b[0x3B] = 0x38;                  /* vactive low byte (1080) */
    b[0x3D] = 0x40;                  /* vactive high nibble (4) */
    b[0x42] = 0x0F;                  /* hmm low byte (527) */
    b[0x43] = 0x28;                  /* vmm low byte (296) */
    b[0x44] = 0x21;                  /* hmm/vmm high nibbles (2, 1) */

    b[126] = 1;                      /* one extension block */
    edid_block_finish(b);
}

static void test_edid_base(void)
{
    uint8_t b[EDID_BLOCK_SIZE];
    make_test_edid(b);

    CHECK(edid_checksum(b) == 0);
    CHECK(edid_validate_block(b));
    CHECK(!edid_validate_block(0));
    b[5] ^= 0xFF;
    CHECK(!edid_validate_block(b));  /* broken header */
    b[5] ^= 0xFF;
    b[127] ^= 0x01;
    CHECK(!edid_validate_block(b));  /* broken checksum */
    b[127] ^= 0x01;

    edid_info_t info;
    CHECK(edid_parse_base(b, &info));
    CHECK(strcmp(info.pnp_id, "KAY") == 0);
    CHECK(info.product_code == 0x1234);
    /* The DTD's exact mm size wins over the 53x30 cm screen bytes. */
    CHECK(info.width_mm == 527 && info.height_mm == 296);
    CHECK(info.dtd_pixel_clock_10khz == 14850);
    CHECK(info.dtd_active_w == 1920 && info.dtd_active_h == 1080);
    CHECK(info.dtd_width_mm == 527 && info.dtd_height_mm == 296);
    CHECK(info.extension_count == 1);

    /* No DTD size: fall back to the cm screen bytes, times 10. */
    b[0x42] = 0; b[0x43] = 0; b[0x44] = 0;
    edid_block_finish(b);
    CHECK(edid_parse_base(b, &info));
    CHECK(info.width_mm == 530 && info.height_mm == 300);

    CHECK(!edid_parse_base(b, 0));
    CHECK(!edid_parse_base(0, &info));
}

/* CTA-861 extension: a Video Data Block with VICs 4, 16, 93 (93 = 0x5D,
 * the native bit set), then a 3-byte Audio Data Block. */
static void make_test_cta(uint8_t *ext)
{
    memset(ext, 0, EDID_BLOCK_SIZE);
    ext[0] = 0x02;                   /* extension tag: CTA-861 */
    ext[1] = 0x03;                   /* revision */
    ext[2] = 4 + 4 + 4;              /* DTD start: after the two data blocks */
    ext[3] = 0x00;                   /* no HDMI/YCbCr flags */
    ext[4] = (2 << 5) | 3;           /* Video Data Block, 3 bytes */
    ext[5] = 4;
    ext[6] = 16;
    ext[7] = 93 | 0x80;              /* native bit, stripped by the parser */
    ext[8] = (1 << 5) | 3;           /* Audio Data Block, 3 bytes */
    ext[9] = 0x09; ext[10] = 0x5A; ext[11] = 0x7F;
    edid_block_finish(ext);
}

static void test_edid_cta(void)
{
    uint8_t ext[EDID_BLOCK_SIZE];
    make_test_cta(ext);

    uint8_t vics[8];
    size_t count = 999;
    CHECK(edid_parse_cta_vics(ext, vics, 8, &count));
    CHECK(count == 3);
    CHECK(vics[0] == 4 && vics[1] == 16 && vics[2] == 93);

    ext[0] = 0x80;                   /* not a CTA-861 block */
    CHECK(!edid_parse_cta_vics(ext, vics, 8, &count));
    ext[0] = 0x02;
    ext[127] ^= 0x01;                /* broken checksum */
    CHECK(!edid_parse_cta_vics(ext, vics, 8, &count));

    CHECK(!edid_parse_cta_vics(0, vics, 8, &count));
    CHECK(!edid_parse_cta_vics(ext, 0, 8, &count));
    CHECK(!edid_parse_cta_vics(ext, vics, 8, 0));
}

/* ------------------------------------------------------------------ */
/* DDC bit-bang against a simulated open-drain bus                     */

/* A fake monitor: listens on the two open-drain lines, implements an I2C
 * slave at 0x30 (E-DDC segment register) and 0x50 (EDID), serving four
 * 128-byte blocks. Lines model open drain exactly: a level is low when
 * either side drives it low, and high only when both release. */
typedef struct {
    int m_sda, m_scl;                /* master side: 1 = released */
    int sda_driven;                  /* slave pulls SDA low */
    int sda, scl;                    /* bus levels as they are now */
    int seen;

    int started, slot, shift;        /* I2C slave state */
    int addr_done, is_seg, rw;
    int reading, first_byte;
    uint8_t segment, pointer, tx;
    uint8_t edid[512];               /* segment 0 and 1: blocks 0..3 */
    uint32_t delay_total;
} fake_ddc_t;

static void fake_start(fake_ddc_t *f)
{
    f->started = 1;
    f->slot = 0;
    f->shift = 0;
    f->addr_done = 0;
    f->is_seg = 0;
    f->reading = 0;
    f->first_byte = 0;
    f->sda_driven = 0;
}

static void fake_stop(fake_ddc_t *f)
{
    f->started = 0;
    f->sda_driven = 0;
}

static uint8_t fake_edid_byte(fake_ddc_t *f)
{
    /* The fake monitor only has two segments; anything else wraps. */
    return f->edid[(((uint32_t)f->segment << 8) + f->pointer) & 0x1FFU];
}

static void fake_scl_rise(fake_ddc_t *f, int level)
{
    if (!f->started)
        return;
    if (f->slot < 8) {
        if (!f->reading)
            f->shift = (uint8_t)((f->shift << 1) | (level & 1));
        f->slot++;
        return;
    }
    f->slot = 9;   /* the ack clock */
    /* In read mode the master's level here says whether it wants more. */
    if (f->reading && level) {
        f->reading = 0;
        f->sda_driven = 0;
    }
}

static void fake_scl_fall(fake_ddc_t *f)
{
    if (!f->started) {
        f->sda_driven = 0;
        return;
    }

    if (f->reading) {
        if (f->slot < 8) {
            /* Put the next data bit on SDA while the clock is low. */
            f->sda_driven = !((f->tx >> (7 - f->slot)) & 1);
        } else if (f->slot == 8) {
            f->sda_driven = 0;   /* ack slot: the master drives SDA */
            f->slot = 9;
        } else {
            /* Byte + ack done. The first byte is already loaded. */
            f->slot = 0;
            f->shift = 0;
            if (f->reading) {
                if (!f->first_byte)
                    f->pointer++;
                f->tx = fake_edid_byte(f);
                f->first_byte = 0;
                f->sda_driven = !((f->tx >> 7) & 1);
            } else {
                f->sda_driven = 0;
            }
        }
        return;
    }

    if (f->slot < 8) {
        f->sda_driven = 0;   /* master drives data and ack */
        return;
    }
    if (f->slot == 8) {
        /* A byte landed; the receiver (us, when addressed) acks it. */
        if (!f->addr_done) {
            uint8_t addr = (uint8_t)(f->shift >> 1);
            if (addr == DDC_ADDR_EDID) {
                f->addr_done = 1;
                f->rw = f->shift & 1;
                f->sda_driven = 1;
                if (f->rw) {
                    f->reading = 1;
                    f->first_byte = 1;
                    f->tx = fake_edid_byte(f);
                }
            } else if (addr == DDC_ADDR_SEGMENT) {
                f->addr_done = 1;
                f->is_seg = 1;
                f->sda_driven = 1;
            } else {
                f->sda_driven = 0;   /* not us: NACK */
            }
        } else if (f->is_seg) {
            f->segment = f->shift;
            f->sda_driven = 1;
        } else {
            f->pointer = f->shift;
            f->sda_driven = 1;
        }
        f->slot = 9;
        return;
    }
    /* Fall after the ack slot: byte fully done. */
    f->slot = 0;
    f->shift = 0;
    f->sda_driven = 0;
}

static void fake_update(fake_ddc_t *f)
{
    int sda = (f->m_sda && f->sda_driven) ? 0 : f->m_sda;
    int scl = f->m_scl;

    if (f->seen) {
        if (scl && f->scl) {
            if (f->sda && !sda)
                fake_start(f);            /* SDA falls while SCL is high */
            else if (!f->sda && sda)
                fake_stop(f);             /* SDA rises while SCL is high */
        }
        if (scl && !f->scl)
            fake_scl_rise(f, sda);
        else if (!scl && f->scl)
            fake_scl_fall(f);
    }
    f->seen = 1;
    f->sda = sda;
    f->scl = scl;
}

static void fake_sda_drive(void *ctx, int low)
{
    fake_ddc_t *f = ctx;
    f->m_sda = !low;
    fake_update(f);
}

static void fake_scl_drive(void *ctx, int low)
{
    fake_ddc_t *f = ctx;
    f->m_scl = !low;
    fake_update(f);
}

static int fake_sda_read(void *ctx) { return ((fake_ddc_t *)ctx)->sda; }
static int fake_scl_read(void *ctx) { return ((fake_ddc_t *)ctx)->scl; }

static void fake_delay(void *ctx, uint32_t us)
{
    ((fake_ddc_t *)ctx)->delay_total += us;
}

static void fake_ddc_init(fake_ddc_t *f)
{
    memset(f, 0, sizeof(*f));
    uint8_t b[EDID_BLOCK_SIZE];
    make_test_edid(b);
    memcpy(f->edid, b, EDID_BLOCK_SIZE);
    make_test_cta(b);
    memcpy(f->edid + 128, b, EDID_BLOCK_SIZE);
    /* Block 2: a second CTA-861 block whose video block holds only VIC 2. */
    memset(b, 0, EDID_BLOCK_SIZE);
    b[0] = 0x02; b[1] = 0x03; b[2] = 8;
    b[4] = (2 << 5) | 1;
    b[5] = 2;
    edid_block_finish(b);
    memcpy(f->edid + 256, b, EDID_BLOCK_SIZE);
    /* Block 3: zeros plus a checksum. */
    memset(b, 0, EDID_BLOCK_SIZE);
    edid_block_finish(b);
    memcpy(f->edid + 384, b, EDID_BLOCK_SIZE);
}

static void test_ddc_gpio(void)
{
    fake_ddc_t fake;
    fake_ddc_init(&fake);

    ddc_gpio_ops_t ops;
    ops.sda_drive = fake_sda_drive;
    ops.scl_drive = fake_scl_drive;
    ops.sda_read = fake_sda_read;
    ops.scl_read = fake_scl_read;
    ops.delay_us = fake_delay;
    ops.ctx = &fake;

    /* Block 0 without ever touching the segment register. */
    uint8_t got[EDID_BLOCK_SIZE], want[EDID_BLOCK_SIZE];
    CHECK(ddc_gpio_read_block(&ops, 0, got));
    make_test_edid(want);
    CHECK(memcmp(got, want, EDID_BLOCK_SIZE) == 0);

    /* Block 1: second half of segment 0 (pointer 0x80, still no segment
     * write). */
    CHECK(ddc_gpio_read_block(&ops, 1, got));
    make_test_cta(want);
    CHECK(memcmp(got, want, EDID_BLOCK_SIZE) == 0);

    /* Blocks from index 2 on go through the segment register at 0x30. */
    CHECK(ddc_gpio_read_block(&ops, 2, got));
    memset(want, 0, EDID_BLOCK_SIZE);
    want[0] = 0x02; want[1] = 0x03; want[2] = 8;
    want[4] = (2 << 5) | 1;
    want[5] = 2;
    edid_block_finish(want);
    CHECK(memcmp(got, want, EDID_BLOCK_SIZE) == 0);

    CHECK(ddc_gpio_read_block(&ops, 3, got));
    memset(want, 0, EDID_BLOCK_SIZE);
    edid_block_finish(want);
    CHECK(memcmp(got, want, EDID_BLOCK_SIZE) == 0);

    /* The segment register was written and the reads used it; the ops
     * table itself is validated before any line is touched. */
    CHECK(fake.delay_total > 0);
    CHECK(!ddc_gpio_read_block(0, 0, got));
    CHECK(!ddc_gpio_read_block(&ops, 0, 0));
}

/* ------------------------------------------------------------------ */
/* Blitter, seams, damage, glyphs                                      */

static uint32_t px_read(const blit_surface_t *s, int32_t x, int32_t y)
{
    const uint8_t *base = s->base_virt;
    if (s->format == BLIT_FMT_RGB565)
        return ((const uint16_t *)(base + (size_t)y * s->stride_bytes))[x];
    return ((const uint32_t *)(base + (size_t)y * s->stride_bytes))[x];
}

static void test_blit_pack(void)
{
    CHECK(blit_bytes_per_pixel(BLIT_FMT_XRGB8888) == 4);
    CHECK(blit_bytes_per_pixel(BLIT_FMT_XBGR8888) == 4);
    CHECK(blit_bytes_per_pixel(BLIT_FMT_RGB565) == 2);
    CHECK(blit_bytes_per_pixel((blit_pixel_format_t)7) == 0);

    CHECK(blit_pack(BLIT_FMT_XRGB8888, 0x112233) == 0xFF112233U);
    CHECK(blit_pack(BLIT_FMT_XBGR8888, 0x112233) == 0xFF332211U);
    CHECK(blit_pack(BLIT_FMT_RGB565, 0x112233) == 0x1106U);
}

static void test_blit_fill(void)
{
    static uint8_t buf[32 * 16 * 4];
    blit_surface_t s = { buf, 32, 16, 32 * 4, BLIT_FMT_XRGB8888 };
    memset(buf, 0, sizeof(buf));

    CHECK(blit_pack(BLIT_FMT_XRGB8888, 0xFF0000) == 0xFFFF0000U);
    blit_fill_rect(&s, (blit_rect_px_t){ 5, 5, 10, 10 }, 0xFF0000);
    CHECK(px_read(&s, 5, 5) == 0xFFFF0000U);
    CHECK(px_read(&s, 14, 14) == 0xFFFF0000U);
    CHECK(px_read(&s, 15, 15) == 0);
    CHECK(px_read(&s, 4, 5) == 0);

    /* Clipping: a rect hanging off the top-left draws only what lands
     * inside. */
    blit_fill_rect(&s, (blit_rect_px_t){ -3, -3, 20, 20 }, 0x00FF00);
    CHECK(px_read(&s, 0, 0) == 0xFF00FF00U);
    CHECK(px_read(&s, 16, 15) == 0xFF00FF00U);
    CHECK(px_read(&s, 17, 0) == 0);
    CHECK(px_read(&s, 0, 15) == 0xFF00FF00U);

    /* Empty and out-of-range rects draw nothing. */
    blit_fill_rect(&s, (blit_rect_px_t){ 0, 0, 0, 5 }, 0xFFFFFF);
    CHECK(px_read(&s, 0, 0) == 0xFF00FF00U);
    blit_fill_rect(&s, (blit_rect_px_t){ 32, 0, 5, 5 }, 0xFFFFFF);
    blit_fill_rect(0, (blit_rect_px_t){ 0, 0, 5, 5 }, 0xFFFFFF);
    s.base_virt = 0;
    blit_fill_rect(&s, (blit_rect_px_t){ 0, 0, 5, 5 }, 0xFFFFFF);
    s.base_virt = buf;

    /* RGB565 packing on a 16-bit surface. */
    static uint8_t buf565[8 * 8 * 2];
    blit_surface_t s565 = { buf565, 8, 8, 8 * 2, BLIT_FMT_RGB565 };
    memset(buf565, 0, sizeof(buf565));
    blit_fill_rect(&s565, (blit_rect_px_t){ 0, 0, 8, 8 }, 0x112233);
    CHECK(px_read(&s565, 3, 3) == 0x1106U);
}

static void test_blit_copy(void)
{
    static uint8_t src_buf[16 * 16 * 4], dst_buf[16 * 16 * 4];
    blit_surface_t src = { src_buf, 16, 16, 16 * 4, BLIT_FMT_XRGB8888 };
    blit_surface_t dst = { dst_buf, 16, 16, 16 * 4, BLIT_FMT_XRGB8888 };
    memset(src_buf, 0, sizeof(src_buf));
    memset(dst_buf, 0, sizeof(dst_buf));

    blit_fill_rect(&src, (blit_rect_px_t){ 0, 0, 16, 16 }, 0x010203);
    blit_copy_rect(&dst, (blit_rect_px_t){ 4, 4, 8, 8 }, &src, (blit_rect_px_t){ 2, 2, 8, 8 });
    CHECK(px_read(&dst, 4, 4) == 0xFF010203U);
    CHECK(px_read(&dst, 11, 11) == 0xFF010203U);
    CHECK(px_read(&dst, 12, 12) == 0);
    CHECK(px_read(&dst, 3, 4) == 0);

    /* Content-aligned with the source hanging off its left edge: the
     * missing source columns are cut, so the destination only receives
     * what the source actually has (dst 2..3 <- src 0..1). */
    memset(dst_buf, 0, sizeof(dst_buf));
    blit_copy_rect(&dst, (blit_rect_px_t){ 0, 0, 4, 4 }, &src, (blit_rect_px_t){ -2, 0, 4, 4 });
    CHECK(px_read(&dst, 0, 0) == 0);
    CHECK(px_read(&dst, 1, 1) == 0);
    CHECK(px_read(&dst, 2, 2) == 0xFF010203U);
    CHECK(px_read(&dst, 3, 3) == 0xFF010203U);
    CHECK(px_read(&dst, 4, 4) == 0);

    /* Format mismatch is a no-op. */
    blit_surface_t other = { dst_buf, 16, 16, 16 * 4, BLIT_FMT_RGB565 };
    blit_copy_rect(&other, (blit_rect_px_t){ 0, 0, 4, 4 }, &src, (blit_rect_px_t){ 0, 0, 4, 4 });
    CHECK(px_read(&dst, 0, 0) == 0);
}

/* The reference's seam check: at fractional scales, adjacent logical
 * panels must share the rounded boundary pixel - no gaps, no overlaps. */
static void test_logical_seams(void)
{
    const double scales[] = { 1.0, 1.25, 1.5, 1.75, 2.0 };
    const double widths[] = { 1, 3, 7, 10, 13, 19, 33, 10.4 };

    for (size_t si = 0; si < sizeof(scales) / sizeof(scales[0]); si++) {
        for (size_t wi = 0; wi < sizeof(widths) / sizeof(widths[0]); wi++) {
            double x = 0;
            int32_t expect_x = 0;
            for (int panel = 0; panel < 3; panel++) {
                blit_rect_logical_t l = { x, 0, widths[wi], 5 };
                blit_rect_px_t r = blit_logical_to_px(l, scales[si]);
                CHECK(r.x == expect_x);        /* no gap, no overlap */
                CHECK(r.w > 0);
                expect_x = r.x + (int32_t)r.w;
                x += widths[wi];
            }
        }
    }

    /* The reference's worked example: 1.25x, panels of 10.4 logical px
     * meet at pixel 13 and pixel 28 (13 + 13, then 15 more). */
    blit_rect_px_t a = blit_logical_to_px((blit_rect_logical_t){ 0, 0, 10.4, 7.6 }, 1.25);
    blit_rect_px_t b = blit_logical_to_px((blit_rect_logical_t){ 10.4, 0, 10.4, 7.6 }, 1.25);
    CHECK(a.x == 0 && a.w == 13);
    CHECK(b.x == 13);
    CHECK(a.x + (int32_t)a.w == b.x);

    /* Degenerate scales and rects. */
    blit_rect_px_t r = blit_logical_to_px((blit_rect_logical_t){ 0, 0, 10, 10 }, 0.0);
    CHECK(r.w == 10);   /* scale 0 treated as 1 */
    r = blit_logical_to_px((blit_rect_logical_t){ 0, 0, 0.2, 0.2 }, 1.5);
    CHECK(r.w == 0 && r.h == 0);
}

static void test_damage(void)
{
    fb_damage_t dmg;
    fb_damage_reset(&dmg);
    CHECK(!dmg.dirty);

    blit_rect_px_t c;
    CHECK(!fb_damage_clip(&dmg, (blit_rect_px_t){ 0, 0, 10, 10 }, &c));
    CHECK(!fb_damage_clip(0, (blit_rect_px_t){ 0, 0, 10, 10 }, &c));

    fb_damage_add_px(&dmg, (blit_rect_px_t){ 5, 5, 10, 10 });
    CHECK(dmg.dirty && dmg.bounds.x == 5 && dmg.bounds.y == 5);
    CHECK(dmg.bounds.w == 10 && dmg.bounds.h == 10);

    /* Zero-size rects are ignored. */
    fb_damage_add_px(&dmg, (blit_rect_px_t){ 50, 50, 0, 10 });
    CHECK(dmg.bounds.x == 5 && dmg.bounds.w == 10);

    /* Merging grows the box on every side. */
    fb_damage_add_px(&dmg, (blit_rect_px_t){ 20, 25, 5, 5 });
    CHECK(dmg.bounds.x == 5 && dmg.bounds.y == 5);
    CHECK(dmg.bounds.w == 20 && dmg.bounds.h == 25);

    CHECK(fb_damage_clip(&dmg, (blit_rect_px_t){ 22, 27, 2, 2 }, &c));
    CHECK(c.x == 22 && c.y == 27 && c.w == 2 && c.h == 2);
    CHECK(!fb_damage_clip(&dmg, (blit_rect_px_t){ 0, 0, 2, 2 }, &c));

    /* flush: copies the damaged bounds between two buffers, then resets. */
    static uint8_t back_buf[32 * 32 * 4], front_buf[32 * 32 * 4];
    blit_surface_t back = { back_buf, 32, 32, 32 * 4, BLIT_FMT_XRGB8888 };
    blit_surface_t front = { front_buf, 32, 32, 32 * 4, BLIT_FMT_XRGB8888 };
    memset(back_buf, 0, sizeof(back_buf));
    memset(front_buf, 0, sizeof(front_buf));
    blit_fill_rect(&back, (blit_rect_px_t){ 2, 2, 3, 3 }, 0x0A0B0C);
    blit_fill_rect(&back, (blit_rect_px_t){ 10, 6, 2, 2 }, 0x0D0E0F);
    fb_damage_add_px(&dmg, (blit_rect_px_t){ 2, 2, 3, 3 });
    fb_damage_add_px(&dmg, (blit_rect_px_t){ 10, 6, 2, 2 });

    CHECK(fb_damage_flush(&front, &back, &dmg));
    CHECK(!dmg.dirty);
    CHECK(px_read(&front, 3, 3) == 0xFF0A0B0CU);
    CHECK(px_read(&front, 11, 7) == 0xFF0D0E0FU);
    CHECK(px_read(&front, 0, 0) == 0);
    CHECK(!fb_damage_flush(&front, &back, &dmg));   /* nothing dirty now */
}

static void test_glyph(void)
{
    /* A 3x5 'T', MSB leftmost. */
    static const uint8_t t_glyph[5] = { 0xE0, 0x40, 0x40, 0x40, 0x40 };

    static uint8_t buf[32 * 16 * 4];
    blit_surface_t s = { buf, 32, 16, 32 * 4, BLIT_FMT_XRGB8888 };
    memset(buf, 0, sizeof(buf));

    fb_glyph_blit(&s, 2, 3, t_glyph, 3, 5, 1, 0x00FF00, 0x0000FF, false, 2);
    /* The bar: rows 0, columns 0-2, each stretched to 2x2 at (2,3). */
    CHECK(px_read(&s, 2, 3) == 0xFF00FF00U);
    CHECK(px_read(&s, 7, 4) == 0xFF00FF00U);
    /* The stem: column 1, rows 1-4. */
    CHECK(px_read(&s, 4, 7) == 0xFF00FF00U);
    CHECK(px_read(&s, 5, 12) == 0xFF00FF00U);
    /* Transparent background: column 0, row 1 stays untouched. */
    CHECK(px_read(&s, 2, 5) == 0);
    CHECK(px_read(&s, 0, 0) == 0);

    memset(buf, 0, sizeof(buf));
    fb_glyph_blit(&s, 2, 3, t_glyph, 3, 5, 1, 0x00FF00, 0x0000FF, true, 2);
    CHECK(px_read(&s, 2, 5) == 0xFF0000FFU);   /* cell filled with bg */

    /* Clipped at the surface edge, with damage merged. */
    memset(buf, 0, sizeof(buf));
    fb_damage_t dmg;
    fb_damage_reset(&dmg);
    CHECK(fb_damage_glyph(&s, 30, 14, t_glyph, 3, 5, 1, 0xFFFFFF, 0, false, 2, &dmg));
    CHECK(dmg.dirty && dmg.bounds.x == 30 && dmg.bounds.y == 14);
    CHECK(dmg.bounds.w == 2 && dmg.bounds.h == 2);
    CHECK(px_read(&s, 31, 15) == 0xFFFFFFFFU);

    CHECK(!fb_damage_glyph(&s, 40, 40, t_glyph, 3, 5, 1, 0xFFFFFF, 0, false, 2, &dmg));
    fb_glyph_blit(0, 0, 0, t_glyph, 3, 5, 1, 0, 0, false, 2);
    fb_glyph_blit(&s, 0, 0, t_glyph, 3, 5, 1, 0, 0, false, 0);
}

/* ------------------------------------------------------------------ */
/* Firmware handoffs: GOP and device tree                              */

static void test_gop_hook(void)
{
    display_mode_t mode;
    blit_pixel_format_t fmt;
    uint8_t edid[EDID_BLOCK_SIZE];

    /* Nothing installed yet. */
    CHECK(!gop_hook_mode(&mode, &fmt, edid));
    CHECK(!gop_hook_install(0));

    gop_handoff_t h;
    memset(&h, 0, sizeof(h));
    h.version = GOP_HANDOFF_VERSION;
    h.struct_size = (uint32_t)sizeof(h);
    h.framebuffer_base = 0x80000000U;
    h.framebuffer_size = 1920U * 1080U * 4U;
    h.horizontal_resolution = 1920;
    h.vertical_resolution = 1080;
    h.pixels_per_scan_line = 1920;
    h.pixel_info.red_mask = 0x00FF0000U;
    h.pixel_info.green_mask = 0x0000FF00U;
    h.pixel_info.blue_mask = 0x000000FFU;
    h.pixel_info.reserved_mask = 0xFF000000U;

    CHECK(gop_hook_install(&h));
    CHECK(gop_hook_mode(&mode, &fmt, edid));
    CHECK(mode.width_px == 1920 && mode.height_px == 1080);
    CHECK(mode.stride_bytes == 1920 * 4);
    CHECK(mode.framebuffer_addr == 0x80000000U);
    CHECK(fmt == BLIT_FMT_XRGB8888);

    /* Byte-swapped (BGR) masks. */
    h.pixel_info.red_mask = 0x000000FFU;
    h.pixel_info.blue_mask = 0x00FF0000U;
    CHECK(gop_hook_install(&h));
    CHECK(gop_hook_mode(&mode, &fmt, 0));
    CHECK(fmt == BLIT_FMT_XBGR8888);

    /* RGB565, stride in pixels times 2 bytes. */
    h.pixel_info.red_mask = 0xF800U;
    h.pixel_info.green_mask = 0x07E0U;
    h.pixel_info.blue_mask = 0x001FU;
    h.pixels_per_scan_line = 960;
    CHECK(gop_hook_install(&h));
    CHECK(gop_hook_mode(&mode, &fmt, 0));
    CHECK(fmt == BLIT_FMT_RGB565);
    CHECK(mode.stride_bytes == 960 * 2);

    /* Version mismatch is refused, and the old handoff survives. */
    h.version = 99;
    h.pixels_per_scan_line = 1;
    CHECK(!gop_hook_install(&h));
    CHECK(gop_hook_mode(&mode, &fmt, 0));
    CHECK(mode.width_px == 1920);

    /* An attached EDID block comes back through the mode call. */
    memset(&h, 0, sizeof(h));
    h.version = GOP_HANDOFF_VERSION;
    h.struct_size = (uint32_t)sizeof(h);
    h.horizontal_resolution = 640;
    h.vertical_resolution = 480;
    h.pixels_per_scan_line = 640;
    h.pixel_info.red_mask = 0x00FF0000U;
    make_test_edid(edid);
    h.edid_addr = (display_u64_t)(uintptr_t)edid;
    h.edid_size = EDID_BLOCK_SIZE;
    CHECK(gop_hook_install(&h));
    uint8_t back[EDID_BLOCK_SIZE];
    memset(back, 0xAA, sizeof(back));
    CHECK(gop_hook_mode(&mode, &fmt, back));
    CHECK(memcmp(back, edid, EDID_BLOCK_SIZE) == 0);
}

/* A tiny FDT builder: header, struct block, strings block. */
typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t struct_off, struct_len;
    size_t strings_off, strings_len;
} fdt_builder;

static void fdtb_put32(fdt_builder *b, size_t off, uint32_t v)
{
    b->buf[off] = (uint8_t)(v >> 24);
    b->buf[off + 1] = (uint8_t)(v >> 16);
    b->buf[off + 2] = (uint8_t)(v >> 8);
    b->buf[off + 3] = (uint8_t)v;
}

static void fdtb_append(fdt_builder *b, const void *data, size_t len)
{
    CHECK(b->struct_off + b->struct_len + len <= b->strings_off);
    memcpy(b->buf + b->struct_off + b->struct_len, data, len);
    b->struct_len += len;
}

static uint32_t fdtb_string(fdt_builder *b, const char *s)
{
    size_t len = strlen(s) + 1;
    size_t start = b->strings_len;
    CHECK(b->strings_off + b->strings_len + len <= b->cap);
    memcpy(b->buf + b->strings_off + b->strings_len, s, len);
    b->strings_len += len;
    return (uint32_t)start;
}

static void fdtb_u32(fdt_builder *b, uint32_t v)
{
    uint8_t t[4];
    t[0] = (uint8_t)(v >> 24);
    t[1] = (uint8_t)(v >> 16);
    t[2] = (uint8_t)(v >> 8);
    t[3] = (uint8_t)v;
    fdtb_append(b, t, 4);
}

static void fdtb_begin_node(fdt_builder *b, const char *name)
{
    static const uint8_t zeros[3];
    fdtb_u32(b, 0x00000001U);   /* FDT_BEGIN_NODE */
    size_t len = strlen(name) + 1;
    fdtb_append(b, name, len);
    fdtb_append(b, zeros, (4 - (len % 4)) % 4);
}

static void fdtb_prop(fdt_builder *b, const char *name, const void *data, size_t len)
{
    static const uint8_t zeros[3];
    fdtb_u32(b, 0x00000003U);   /* FDT_PROP */
    fdtb_u32(b, (uint32_t)len);
    fdtb_u32(b, fdtb_string(b, name));
    fdtb_append(b, data, len);
    fdtb_append(b, zeros, (4 - (len % 4)) % 4);
}

static void fdtb_end_node(fdt_builder *b)
{
    fdtb_u32(b, 0x00000002U);   /* FDT_END_NODE */
}

static void fdtb_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void fdtb_finish(fdt_builder *b)
{
    fdtb_u32(b, 0x00000009U);   /* FDT_END */
    fdtb_put32(b, 0, 0xD00DFEEDU);          /* magic */
    fdtb_put32(b, 4, (uint32_t)b->cap);     /* totalsize */
    fdtb_put32(b, 8, (uint32_t)b->struct_off);
    fdtb_put32(b, 12, (uint32_t)b->strings_off);
}

/* The builder, with NOP tokens between properties: real device trees
 * carry them (removed properties leave NOPs behind). */
static void build_simple_fdt(uint8_t *buf, size_t cap, uint32_t base_hi,
                             const char *compatible, const char *format,
                             uint32_t stride);

static void build_simple_fdt_nops(uint8_t *buf, size_t cap, uint32_t base_hi,
                                  const char *format, uint32_t stride)
{
    static const uint8_t one_be[4] = { 0, 0, 0, 1 };
    uint8_t tmp[4], reg[8];

    fdt_builder b;
    memset(buf, 0, cap);
    b.buf = buf;
    b.cap = cap;
    b.struct_off = 40;
    b.struct_len = 0;
    b.strings_off = 40 + 512;
    b.strings_len = 0;

    fdtb_begin_node(&b, "");
    fdtb_prop(&b, "#address-cells", one_be, 4);
    fdtb_u32(&b, 0x00000004U);   /* FDT_NOP */
    fdtb_prop(&b, "#size-cells", one_be, 4);
    fdtb_begin_node(&b, "chosen");
    fdtb_u32(&b, 0x00000004U);   /* FDT_NOP */
    fdtb_begin_node(&b, "framebuffer@0");
    fdtb_u32(&b, 0x00000004U);   /* FDT_NOP */
    fdtb_prop(&b, "compatible", "simple-framebuffer", 19);
    fdtb_be32(reg, base_hi);
    fdtb_be32(reg + 4, 1920U * 1080U * 4U);
    fdtb_prop(&b, "reg", reg, 8);
    fdtb_u32(&b, 0x00000004U);   /* FDT_NOP */
    fdtb_be32(tmp, 1920);
    fdtb_prop(&b, "width", tmp, 4);
    fdtb_be32(tmp, 1080);
    fdtb_prop(&b, "height", tmp, 4);
    fdtb_be32(tmp, stride);
    fdtb_prop(&b, "stride", tmp, 4);
    fdtb_prop(&b, "format", format, strlen(format) + 1);
    fdtb_end_node(&b);
    fdtb_end_node(&b);
    fdtb_end_node(&b);
    fdtb_finish(&b);
}

/* A tree whose totalsize stops mid-property: the walker must refuse it
 * rather than read past the buffer. */
static void build_simple_fdt_truncated(uint8_t *buf, size_t cap)
{
    fdt_builder b;
    build_simple_fdt(buf, cap, 0x80000000U, "simple-framebuffer",
                     "x8r8g8b8", 7680);
    /* Claim half the real size (header + a bit): the fb node now lies
     * beyond what the header admits. */
    b.buf = buf;
    fdtb_put32(&b, 4, 64);
}

/* The tree the CI firmware-fb boot uses: QEMU virt's root declares
 * two address/size cells (not the builder's usual 1/1), and the UEFI
 * stub's framebuffer node lives under /chosen with a two-cell reg. */
static void build_qemu_style_fdt(uint8_t *buf, size_t cap)
{
    static const uint8_t two_be[4] = { 0, 0, 0, 2 };
    uint8_t tmp[4], reg[16];

    fdt_builder b;
    memset(buf, 0, cap);
    b.buf = buf;
    b.cap = cap;
    b.struct_off = 40;
    b.struct_len = 0;
    b.strings_off = 40 + 512;
    b.strings_len = 0;

    fdtb_begin_node(&b, "");
    fdtb_prop(&b, "#address-cells", two_be, 4);
    fdtb_prop(&b, "#size-cells", two_be, 4);
    fdtb_begin_node(&b, "chosen");
    fdtb_begin_node(&b, "framebuffer@60000000");
    fdtb_prop(&b, "compatible", "simple-framebuffer", 19);
    fdtb_be32(reg, 0);
    fdtb_be32(reg + 4, 0x60000000U);
    fdtb_be32(reg + 8, 0);
    fdtb_be32(reg + 12, 0x800000U);
    fdtb_prop(&b, "reg", reg, 16);
    fdtb_be32(tmp, 1280);
    fdtb_prop(&b, "width", tmp, 4);
    fdtb_be32(tmp, 800);
    fdtb_prop(&b, "height", tmp, 4);
    fdtb_be32(tmp, 5120);
    fdtb_prop(&b, "stride", tmp, 4);
    fdtb_prop(&b, "format", "x8r8g8b8", 9);
    fdtb_end_node(&b);
    fdtb_end_node(&b);
    fdtb_end_node(&b);
    fdtb_finish(&b);
}

static void build_simple_fdt(uint8_t *buf, size_t cap, uint32_t base_hi,
                             const char *compatible, const char *format,
                             uint32_t stride)
{
    static const uint8_t one_be[4] = { 0, 0, 0, 1 };
    uint8_t tmp[4], reg[8];

    fdt_builder b;
    memset(buf, 0, cap);
    b.buf = buf;
    b.cap = cap;
    b.struct_off = 40;
    b.struct_len = 0;
    b.strings_off = 40 + 512;
    b.strings_len = 0;

    fdtb_begin_node(&b, "");
    fdtb_prop(&b, "#address-cells", one_be, 4);
    fdtb_prop(&b, "#size-cells", one_be, 4);
    fdtb_begin_node(&b, "chosen");
    fdtb_begin_node(&b, "framebuffer@0");
    if (compatible)
        fdtb_prop(&b, "compatible", compatible, strlen(compatible) + 1);
    fdtb_be32(reg, base_hi);
    fdtb_be32(reg + 4, 1920U * 1080U * 4U);
    fdtb_prop(&b, "reg", reg, 8);
    fdtb_be32(tmp, 1920);
    fdtb_prop(&b, "width", tmp, 4);
    fdtb_be32(tmp, 1080);
    fdtb_prop(&b, "height", tmp, 4);
    fdtb_be32(tmp, stride);
    fdtb_prop(&b, "stride", tmp, 4);
    fdtb_prop(&b, "format", format, strlen(format) + 1);
    fdtb_end_node(&b);
    fdtb_end_node(&b);
    fdtb_end_node(&b);
    fdtb_finish(&b);
}

static void test_simplefb(void)
{
    static uint8_t fdt[1024];
    static uint8_t fdt2[1024];
    display_mode_t mode;
    blit_pixel_format_t fmt;

    build_simple_fdt(fdt, sizeof(fdt), 0x80000000U, "simple-framebuffer",
                     "x8r8g8b8", 7680);
    CHECK(simplefb_from_fdt(fdt, &mode, &fmt));
    CHECK(mode.width_px == 1920 && mode.height_px == 1080);
    CHECK(mode.stride_bytes == 7680);
    CHECK(mode.framebuffer_addr == 0x80000000U);
    CHECK(fmt == BLIT_FMT_XRGB8888);

    /* The BGR and 16-bit format strings map to the other formats. */
    build_simple_fdt(fdt, sizeof(fdt), 0x80000000U, "simple-framebuffer",
                     "x8b8g8r8", 7680);
    CHECK(simplefb_from_fdt(fdt, &mode, &fmt));
    CHECK(fmt == BLIT_FMT_XBGR8888);
    build_simple_fdt(fdt, sizeof(fdt), 0x80000000U, "simple-framebuffer",
                     "r5g6b5", 3840);
    CHECK(simplefb_from_fdt(fdt, &mode, &fmt));
    CHECK(fmt == BLIT_FMT_RGB565);

    /* An unknown format string, a foreign compatible, and a bad magic
     * are all refused. */
    build_simple_fdt(fdt, sizeof(fdt), 0x80000000U, "simple-framebuffer",
                     "b6g6r6", 3840);
    CHECK(!simplefb_from_fdt(fdt, &mode, &fmt));
    build_simple_fdt(fdt, sizeof(fdt), 0x80000000U, "display,vga",
                     "x8r8g8b8", 7680);
    CHECK(!simplefb_from_fdt(fdt, &mode, &fmt));
    build_simple_fdt(fdt, sizeof(fdt), 0x80000000U, "simple-framebuffer",
                     "x8r8g8b8", 7680);
    fdt[0] = 0xDE;
    CHECK(!simplefb_from_fdt(fdt, &mode, &fmt));

    /* Real-tree features: NOP tokens between properties parse the same,
     * and a tree that claims less size than its nodes occupy is refused
     * (the walker reads nothing past the header's word). */
    build_simple_fdt_nops(fdt, sizeof(fdt), 0x80000000U, "x8r8g8b8", 7680);
    CHECK(simplefb_from_fdt(fdt, &mode, &fmt));
    CHECK(mode.width_px == 1920 && mode.framebuffer_addr == 0x80000000U);

    build_simple_fdt_truncated(fdt2, sizeof(fdt2));
    CHECK(!simplefb_from_fdt(fdt2, &mode, &fmt));

    /* The QEMU-style tree the CI boot hands over (2/2 root cells, the
     * node under /chosen): parses to the mode the DTB-maker script
     * describes, 1280x800 at 0x60000000. */
    build_qemu_style_fdt(fdt2, sizeof(fdt2));
    CHECK(simplefb_from_fdt(fdt2, &mode, &fmt));
    CHECK(mode.width_px == 1280 && mode.height_px == 800);
    CHECK(mode.stride_bytes == 5120 && mode.framebuffer_addr == 0x60000000U);
    CHECK(fmt == BLIT_FMT_XRGB8888);

    CHECK(!simplefb_from_fdt(0, &mode, &fmt));
    CHECK(!simplefb_from_fdt(fdt, 0, &fmt));
    CHECK(!simplefb_from_fdt(fdt, &mode, 0));
}

static void test_hidpi_metrics_for_display(void)
{
    hidpi_metrics_t m;
    hidpi_source_t src;
    display_mode_t mode;

    /* EDID path: 1920x1080 on the 527x296 mm test panel -> 92.5 DPI
     * (1920 / (527/25.4)), below the baseline: scale 1. The mm size
     * rides out of the call too. */
    uint8_t edid[EDID_BLOCK_SIZE];
    make_test_edid(edid);
    mode = (display_mode_t){ 1920, 1080, 7680, 0, 0, 0 };
    CHECK(hidpi_metrics_for_display(&mode, edid, &m, &src));
    CHECK(src == HIDPI_SOURCE_EDID);
    CHECK(mode.width_mm == 527 && mode.height_mm == 296);
    CHECK_DBL(m.dpi_x, 92.539, 0.01);
    CHECK(m.integer_scale == 1);
    CHECK(m.fractional_scale == 1.0);
    CHECK(m.logical_width == 1920 && m.logical_height == 1080);

    /* Twice the pixels per axis on the same panel: about 185 DPI,
     * scale 2 - 4K on a 20.7" panel. Logical stays 1080p-sized. */
    mode = (display_mode_t){ 3840, 2160, 15360, 0, 0, 0 };
    CHECK(hidpi_metrics_for_display(&mode, edid, &m, &src));
    CHECK(src == HIDPI_SOURCE_EDID);
    CHECK_DBL(m.dpi_x, 185.078, 0.01);
    CHECK(m.integer_scale == 2);
    CHECK(m.logical_width == 1920 && m.logical_height == 1080);

    /* EDID without a DTD size: the cm screen bytes serve (530x300 mm). */
    make_test_edid(edid);
    edid[0x42] = 0; edid[0x43] = 0; edid[0x44] = 0;
    edid_block_finish(edid);
    mode = (display_mode_t){ 1920, 1080, 7680, 0, 0, 0 };
    CHECK(hidpi_metrics_for_display(&mode, edid, &m, &src));
    CHECK(src == HIDPI_SOURCE_EDID);
    CHECK(mode.width_mm == 530 && mode.height_mm == 300);

    /* A broken EDID is the same as none: 96 DPI fallback, scale 1. */
    make_test_edid(edid);
    edid[127] ^= 0x40;
    mode = (display_mode_t){ 1024, 768, 4096, 0, 0, 0 };
    CHECK(hidpi_metrics_for_display(&mode, edid, &m, &src));
    CHECK(src == HIDPI_SOURCE_96DPI_FALLBACK);
    CHECK(m.integer_scale == 1);
    CHECK(m.logical_width == 1024 && m.logical_height == 768);

    /* NULL EDID, same story. */
    mode = (display_mode_t){ 1024, 768, 4096, 0, 0, 0 };
    CHECK(hidpi_metrics_for_display(&mode, 0, &m, &src));
    CHECK(src == HIDPI_SOURCE_96DPI_FALLBACK);
    CHECK(mode.width_mm == 271);

    /* A preset mm size wins over the EDID and says so. */
    make_test_edid(edid);
    mode = (display_mode_t){ 1920, 1080, 7680, 480, 270, 0 };
    CHECK(hidpi_metrics_for_display(&mode, edid, &m, &src));
    CHECK(src == HIDPI_SOURCE_MODE_MM);
    CHECK_DBL(m.dpi_x, 101.6, 0.01);     /* exactly 96 DPI baseline * 1.058 */
    CHECK(m.integer_scale == 1);

    /* No pixel size: refused, source untouched. */
    mode = (display_mode_t){ 0, 0, 0, 0, 0, 0 };
    src = HIDPI_SOURCE_EDID;
    CHECK(!hidpi_metrics_for_display(&mode, 0, &m, &src));
    CHECK(src == HIDPI_SOURCE_EDID);
    CHECK(!hidpi_metrics_for_display(0, 0, &m, &src));
    mode = (display_mode_t){ 1920, 1080, 7680, 0, 0, 0 };
    CHECK(!hidpi_metrics_for_display(&mode, 0, 0, &src));
}

int main(void)
{
    test_hidpi_metrics();
    test_hidpi_96dpi_fallback();
    test_hidpi_metrics_for_display();
    test_edid_base();
    test_edid_cta();
    test_ddc_gpio();
    test_blit_pack();
    test_blit_fill();
    test_blit_copy();
    test_logical_seams();
    test_damage();
    test_glyph();
    test_gop_hook();
    test_simplefb();

    if (failures) {
        printf("%d FAILURE(S)\n", failures);
        return 1;
    }
    printf("ALL PASSED\n");
    return 0;
}
