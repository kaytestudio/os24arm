/* drivers/display/edid.h - EDID blocks: validation, base parsing, CTA-861
 *
 * Reads nothing itself: ddc_gpio.c moves the bytes, everything here
 * validates and parses. All offsets below are EDID 1.x base-block offsets
 * as the DDC/E-DDC specs lay them out.
 */

#ifndef DRIVERS_DISPLAY_EDID_H
#define DRIVERS_DISPLAY_EDID_H

#include "types.h"

#define EDID_BLOCK_SIZE 128

/* DDC I2C addresses: the EDID itself sits at 0x50; E-DDC's segment
 * register (for blocks beyond index 1) at 0x30. */
#define DDC_ADDR_EDID    0x50U
#define DDC_ADDR_SEGMENT 0x30U

typedef struct {
    char     pnp_id[4];             /* three 5-bit letters (bytes 8-9) + NUL */
    uint16_t product_code;          /* bytes 10-11, little-endian per EDID 1.x */
    /* Panel size: the preferred DTD's exact mm size when it has one,
     * else the screen-size bytes (0x15/0x16, cm) times 10, else 0
     * (the caller falls back to 96 DPI). */
    uint32_t width_mm, height_mm;
    /* The preferred Detailed Timing Descriptor at 0x36. */
    uint32_t dtd_pixel_clock_10khz; /* bytes 0-1, little-endian, 10 kHz units */
    uint32_t dtd_active_w, dtd_active_h;
    uint32_t dtd_width_mm, dtd_height_mm;
    uint8_t  extension_count;       /* byte 126: 128-byte blocks after the base */
} edid_info_t;

/* Sum of all 128 bytes mod 256; the monitor picks the last byte so a
 * valid block sums to 0. */
uint8_t edid_checksum(const uint8_t block[EDID_BLOCK_SIZE]);

/* Base block 0: the fixed header (00 FF FF FF FF FF FF 00) plus the
 * checksum. Extension blocks have no header, so for those check the
 * checksum only (edid_parse_cta_vics does). */
bool edid_validate_block(const uint8_t block[EDID_BLOCK_SIZE]);

bool edid_parse_base(const uint8_t block[EDID_BLOCK_SIZE], edid_info_t *out);

/* CTA-861 extension block (tag 0x02): walks the Data Blocks up to the
 * DTD offset (byte 2) and collects the Short Video Descriptors' VICs,
 * high bit (native) stripped. False unless the block really is a
 * checksummed CTA-861 block. */
bool edid_parse_cta_vics(const uint8_t ext[EDID_BLOCK_SIZE],
                         uint8_t *vics_out, size_t max_vics, size_t *count);

/* ddc_gpio.c: an open-drain GPIO bit-banged I2C master for DDC. "low"
 * means drive the line low; 0 releases it to High-Z so the board's
 * pull-up asserts the high level - never drive SDA/SCL high directly,
 * a monitor holding either low would short the pin. sda_read/scl_read
 * return the level (1 = high). delay_us is the half-bit wait (5 us keeps
 * DDC inside its 100 kHz limit); scl_read is optional and only used to
 * wait out a monitor's clock stretching. */
typedef struct {
    void (*sda_drive)(void *ctx, int low);
    void (*scl_drive)(void *ctx, int low);
    int  (*sda_read)(void *ctx);
    int  (*scl_read)(void *ctx);    /* NULL: no stretching support */
    void (*delay_us)(void *ctx, uint32_t us);
    void *ctx;
} ddc_gpio_ops_t;

/* Read one 128-byte EDID block: 0 is the base block, 1 the first
 * extension. Blocks from index 2 on live in 256-byte segments the
 * monitor serves through the E-DDC segment register at 0x30. */
bool ddc_gpio_read_block(const ddc_gpio_ops_t *ops, uint8_t block_index,
                         uint8_t out[EDID_BLOCK_SIZE]);

#endif /* DRIVERS_DISPLAY_EDID_H */
