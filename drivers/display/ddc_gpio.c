/* drivers/display/ddc_gpio.c - DDC over open-drain GPIO I2C, bit-banged
 *
 * The line contract lives in edid.h (ddc_gpio_ops_t): drive low or
 * release, never drive high - the pull-ups assert the high level, and a
 * monitor holding a line low must not be fought. The board supplies the
 * GPIO ops, so the same master logic runs on any GPIO controller (RPi,
 * BeagleBone) with nothing here knowing the register layout.
 */

#include "edid.h"

/* Half the I2C bit time: 5 us keeps DDC inside its 100 kHz limit. */
#define DDC_HALF_BIT_US 5U

/* How many half-bit waits to tolerate a monitor holding SCL low (clock
 * stretching) before giving up: about 2.5 ms, well over any real stall. */
#define DDC_STRETCH_TRIES 500U

static void ddc_wait(const ddc_gpio_ops_t *ops, uint32_t us)
{
    ops->delay_us(ops->ctx, us);
}

static void ddc_sda_low(const ddc_gpio_ops_t *ops)
{
    ops->sda_drive(ops->ctx, 1);
}

static void ddc_sda_release(const ddc_gpio_ops_t *ops)
{
    ops->sda_drive(ops->ctx, 0);
}

/* Release SCL and wait out any clock stretching; a stuck line ends the
 * wait after DDC_STRETCH_TRIES so a dead monitor can't hang the kernel. */
static void ddc_scl_release(const ddc_gpio_ops_t *ops)
{
    ops->scl_drive(ops->ctx, 0);
    if (ops->scl_read) {
        for (uint32_t i = 0; i < DDC_STRETCH_TRIES && ops->scl_read(ops->ctx) == 0; i++)
            ddc_wait(ops, DDC_HALF_BIT_US);
    }
}

static void ddc_scl_low(const ddc_gpio_ops_t *ops)
{
    ops->scl_drive(ops->ctx, 1);
}

/* START (or repeated START): SDA must fall while SCL is high, so both
 * lines are released first whether this comes from idle or from the ack
 * slot that ends a byte. */
static void ddc_start(const ddc_gpio_ops_t *ops)
{
    ddc_scl_release(ops);
    ddc_sda_release(ops);
    ddc_wait(ops, DDC_HALF_BIT_US);
    ddc_sda_low(ops);
    ddc_wait(ops, DDC_HALF_BIT_US);
    ddc_scl_low(ops);
    ddc_wait(ops, DDC_HALF_BIT_US);
}

static void ddc_stop(const ddc_gpio_ops_t *ops)
{
    ddc_scl_low(ops);
    ddc_wait(ops, DDC_HALF_BIT_US);
    ddc_sda_low(ops);
    ddc_wait(ops, DDC_HALF_BIT_US);
    ddc_scl_release(ops);
    ddc_wait(ops, DDC_HALF_BIT_US);
    ddc_sda_release(ops);   /* SDA rises while SCL is high: STOP */
    ddc_wait(ops, DDC_HALF_BIT_US);
}

/* One byte out, MSB first. Returns false on NACK. */
static bool ddc_write_byte(const ddc_gpio_ops_t *ops, uint8_t byte)
{
    for (int i = 7; i >= 0; i--) {
        if ((byte >> i) & 1)
            ddc_sda_release(ops);
        else
            ddc_sda_low(ops);
        ddc_wait(ops, DDC_HALF_BIT_US);
        ddc_scl_release(ops);
        ddc_wait(ops, DDC_HALF_BIT_US);
        ddc_scl_low(ops);
    }

    /* Ack slot: release SDA so the receiver can pull it low. */
    ddc_sda_release(ops);
    ddc_wait(ops, DDC_HALF_BIT_US);
    ddc_scl_release(ops);
    ddc_wait(ops, DDC_HALF_BIT_US);
    int ack = ops->sda_read(ops->ctx);
    ddc_scl_low(ops);
    return ack == 0;
}

/* One byte in, MSB first. master_ack drives the ack slot low (more
 * bytes wanted); the last byte of a read is NACKed to end the transfer. */
static uint8_t ddc_read_byte(const ddc_gpio_ops_t *ops, bool master_ack)
{
    uint8_t byte = 0U;

    for (int i = 7; i >= 0; i--) {
        ddc_scl_low(ops);
        ddc_sda_release(ops);   /* the monitor drives its bit */
        ddc_wait(ops, DDC_HALF_BIT_US);
        ddc_scl_release(ops);
        ddc_wait(ops, DDC_HALF_BIT_US);
        if (ops->sda_read(ops->ctx))
            byte |= (uint8_t)(1U << i);
    }

    ddc_scl_low(ops);
    ddc_wait(ops, DDC_HALF_BIT_US);
    if (master_ack)
        ddc_sda_low(ops);
    else
        ddc_sda_release(ops);
    ddc_wait(ops, DDC_HALF_BIT_US);
    ddc_scl_release(ops);
    ddc_wait(ops, DDC_HALF_BIT_US);
    ddc_scl_low(ops);
    ddc_wait(ops, DDC_HALF_BIT_US);
    ddc_sda_release(ops);
    return byte;
}

bool ddc_gpio_read_block(const ddc_gpio_ops_t *ops, uint8_t block_index,
                         uint8_t out[EDID_BLOCK_SIZE])
{
    if (!ops || !ops->sda_drive || !ops->scl_drive || !ops->sda_read ||
        !ops->delay_us || !out)
        return false;

    /* Idle with both lines released, so the pull-ups assert high. */
    ddc_sda_release(ops);
    ddc_scl_release(ops);
    ddc_wait(ops, DDC_HALF_BIT_US);

    /* E-DDC: blocks 0 and 1 are segment 0, the power-on default, so no
     * segment write; blocks from index 2 need the segment register at
     * 0x30 pointed at (block >> 1) first. */
    if (block_index >= 2U) {
        ddc_start(ops);
        if (!ddc_write_byte(ops, (uint8_t)(DDC_ADDR_SEGMENT << 1)) ||
            !ddc_write_byte(ops, (uint8_t)(block_index >> 1))) {
            ddc_stop(ops);
            return false;
        }
    }

    ddc_start(ops);
    if (!ddc_write_byte(ops, (uint8_t)(DDC_ADDR_EDID << 1)) ||
        !ddc_write_byte(ops, (uint8_t)((block_index & 1U) << 7))) {
        /* The byte written to 0xA0 is the offset within the segment:
         * 0x00 for the first 128 bytes, 0x80 for the second. */
        ddc_stop(ops);
        return false;
    }

    ddc_start(ops);   /* repeated start: turn the bus around, read */
    if (!ddc_write_byte(ops, (uint8_t)((DDC_ADDR_EDID << 1) | 1U))) {
        ddc_stop(ops);
        return false;
    }

    for (uint32_t i = 0; i < EDID_BLOCK_SIZE; i++)
        out[i] = ddc_read_byte(ops, i < EDID_BLOCK_SIZE - 1U);

    ddc_stop(ops);
    return true;
}
