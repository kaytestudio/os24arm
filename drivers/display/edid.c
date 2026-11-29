/* drivers/display/edid.c - EDID blocks: validation, base parsing, CTA-861 */

#include "edid.h"

uint8_t edid_checksum(const uint8_t block[EDID_BLOCK_SIZE])
{
    uint8_t sum = 0U;
    for (size_t i = 0; i < EDID_BLOCK_SIZE; i++)
        sum = (uint8_t)(sum + block[i]);
    return sum;
}

bool edid_validate_block(const uint8_t block[EDID_BLOCK_SIZE])
{
    static const uint8_t hdr[8] = { 0x00U, 0xFFU, 0xFFU, 0xFFU,
                                    0xFFU, 0xFFU, 0xFFU, 0x00U };
    if (!block)
        return false;
    for (size_t i = 0; i < 8U; i++)
        if (block[i] != hdr[i])
            return false;
    return edid_checksum(block) == 0U;
}

bool edid_parse_base(const uint8_t block[EDID_BLOCK_SIZE], edid_info_t *out)
{
    if (!block || !out || !edid_validate_block(block))
        return false;

    /* Bytes 8-9: three 5-bit letters, big-endian, each value 1..26.
     * A value of 0 is reserved and shown as '-'. */
    uint8_t b8 = block[8], b9 = block[9];
    uint8_t c1 = (uint8_t)((b8 >> 2) & 0x1FU);
    uint8_t c2 = (uint8_t)(((b8 & 0x03U) << 3) | ((b9 >> 5) & 0x07U));
    uint8_t c3 = (uint8_t)(b9 & 0x1FU);
    out->pnp_id[0] = (c1 >= 1U && c1 <= 26U) ? (char)('A' + c1 - 1) : '-';
    out->pnp_id[1] = (c2 >= 1U && c2 <= 26U) ? (char)('A' + c2 - 1) : '-';
    out->pnp_id[2] = (c3 >= 1U && c3 <= 26U) ? (char)('A' + c3 - 1) : '-';
    out->pnp_id[3] = '\0';

    /* The product code is little-endian, unlike the letters above it. */
    out->product_code = (uint16_t)(block[10] | ((uint16_t)block[11] << 8));

    /* Preferred DTD (0x36, 18 bytes): pixel clock in 10 kHz units, active
     * pixels split low byte + high nibble across the blanking bytes, and
     * the panel's exact mm size in bytes 12-14. */
    const uint8_t *dtd = block + 0x36;
    out->dtd_pixel_clock_10khz = (uint32_t)dtd[0] | ((uint32_t)dtd[1] << 8);
    out->dtd_active_w = (uint32_t)dtd[2] | (((uint32_t)dtd[4] >> 4) << 8);
    out->dtd_active_h = (uint32_t)dtd[5] | (((uint32_t)dtd[7] >> 4) << 8);
    out->dtd_width_mm  = (uint32_t)dtd[12] | (((uint32_t)dtd[14] >> 4) << 8);
    out->dtd_height_mm = (uint32_t)dtd[13] | (((uint32_t)dtd[14] & 0x0FU) << 8);

    /* The DTD's mm size is exact; the screen-size bytes at 0x15/0x16 are
     * centimeters and only a fallback. 0 in both means "no DTD size". */
    if (out->dtd_width_mm && out->dtd_height_mm) {
        out->width_mm = out->dtd_width_mm;
        out->height_mm = out->dtd_height_mm;
    } else {
        out->width_mm = (uint32_t)block[0x15] * 10U;
        out->height_mm = (uint32_t)block[0x16] * 10U;
    }

    out->extension_count = block[126];
    return true;
}

bool edid_parse_cta_vics(const uint8_t ext[EDID_BLOCK_SIZE],
                         uint8_t *vics_out, size_t max_vics, size_t *count)
{
    if (!ext || ext[0] != 0x02U || !vics_out || !count)
        return false;

    if (edid_checksum(ext) != 0U)
        return false;

    /* Byte 2 is the DTD start offset; blocks end there. A bogus value
     * limits the walk to the byte before the checksum instead. */
    size_t d = (ext[2] >= 4U && ext[2] <= 127U) ? (size_t)ext[2] : 127U;

    size_t idx = 4U, n = 0U;
    while (idx < d) {
        uint8_t hdr = ext[idx++];
        uint8_t tag = (uint8_t)((hdr >> 5) & 0x07U);
        size_t len = (size_t)(hdr & 0x1FU);

        if (idx + len > d)
            break;

        if (tag == 2U) { /* Video Data Block */
            for (size_t b = 0; b < len && n < max_vics; b++)
                vics_out[n++] = (uint8_t)(ext[idx + b] & 0x7FU);
        }
        idx += len;
    }

    *count = n;
    return true;
}
