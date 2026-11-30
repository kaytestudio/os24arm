/* rpi_sdhost.c - the Raspberry Pi's SD card slot, for the RPI3 kernel.
 *
 * The BCM2835/2837 SDHOST controller at 0x3F202000 is the only card
 * controller QEMU's raspi3b models (-sd lands on its bus; the Arasan EMMC
 * SDHCI is not emulated), and the plain-SDHCI driver in sdhci.c does not
 * speak its register set: one CMD register you write the opcode plus flags
 * into (NEW | response width | read/write), RSP0..3 for responses, and a
 * word-wide FIFO at SDDATA sized by HBCT/HBLC before the command. So this
 * is its own small SD stack: the standard card protocol (CMD0/8/ACMD41/
 * CMD2/3/9/7/16, then CMD17/CMD24 per block - the same sequence sdhci.c
 * drives over standard controllers) with SDHOST mechanics.
 *
 * QEMU specifics this is written against (hw/sd/bcm2835_sdhost.c): a
 * command completes synchronously (SDCMD's NEW flag is already clear and
 * FAIL_FLAG set on error when it is read back), R2 responses are the raw
 * 16 register bytes - no CRC byte, so csd[0]=RSP3 .. csd[3]=RSP0 puts CSD
 * bit k at csd[k>>5] bit k&31 - and SDDATA reads trickle the FIFO back
 * full, so polling DATA_FLAG before each word works on both the model and
 * real hardware. No GPIO/pin muxing here: the firmware's config.txt sets
 * the card domain up, and this kernel's own PL011 prompt needed no DT.
 */

#include "types.h"
#include "string.h"
#include "blkdev.h"
#include "kprintf.h"

#define SDHOST_BASE 0x3F202000u     /* BCM2837_PERI_BASE + 0x202000 */

#define R_SDCMD   0x00
#define R_SDARG   0x04
#define R_SDTOUT  0x08
#define R_SDCDIV  0x0c
#define R_SDRSP0  0x10
#define R_SDHSTS  0x20
#define R_SDVDD   0x30
#define R_SDEDM   0x34
#define R_SDHCFG  0x38
#define R_SDHBCT  0x3c
#define R_SDDATA  0x40
#define R_SDHBLC  0x50

#define CMD_NEW_FLAG      0x8000u
#define CMD_FAIL_FLAG     0x4000u
#define CMD_BUSYWAIT      0x800u
#define CMD_NO_RESPONSE   0x400u
#define CMD_LONG_RESPONSE 0x200u
#define CMD_WRITE_CMD     0x80u
#define CMD_READ_CMD      0x40u
#define CMD_CMD_MASK      0x3fu

/* SDHSTS bits; the register clears on a 1 write. */
#define HSTS_DATA_FLAG     0x01u
#define HSTS_FIFO_ERROR    0x08u
#define HSTS_CRC7_ERROR    0x10u
#define HSTS_CRC16_ERROR   0x20u
#define HSTS_CMD_TIME_OUT  0x40u
#define HSTS_REW_TIME_OUT  0x80u
#define HSTS_ERRORS        (HSTS_REW_TIME_OUT | HSTS_CMD_TIME_OUT | \
                            HSTS_CRC16_ERROR | HSTS_CRC7_ERROR | \
                            HSTS_FIFO_ERROR)

#define SDHCFG_WIDE_EXT_BUS (1u << 2)

#define SECTOR_BYTES  512u
#define POLL_LIMIT    5000000u      /* register polls before giving up */

typedef struct {
    uint32_t rca;           /* relative card address (CMD3)              */
    int      high_capacity; /* SDHC/SDXC: block (not byte) addressing    */
    int64_t  sectors;
} sd_card_t;

static sd_card_t g_card;
static blkdev_t  g_sd_dev;

static uint32_t rd(unsigned reg)             { return *(volatile uint32_t *)(SDHOST_BASE + reg); }
static void     wr(unsigned reg, uint32_t v) { *(volatile uint32_t *)(SDHOST_BASE + reg) = v; }

static void delay_polls(uint32_t n)
{
    for (volatile uint32_t i = 0; i < n; i++)
        __asm__ volatile("nop");
}

/* Response widths, named like sdhci.c's. */
#define R_NONE (CMD_NO_RESPONSE)                          /* no response */
#define R1     0u                                         /* 48 bit      */
#define R1B    (CMD_BUSYWAIT)                             /* 48 + busy   */
#define R2     (CMD_LONG_RESPONSE)                        /* 136 bit     */
#define R3     0u                                         /* 48 (OCR)    */
#define R6     0u                                         /* 48 (RCA)    */
#define R7     0u                                         /* 48 (IF_COND)*/

/* One command: ARG, then opcode plus flags with the NEW flag. Returns 0
 * and fills resp[4] (response words, RSP0 first) on success. The data
 * flags (READ/WRITE) are set by the block code, never here. */
static int sd_cmd(unsigned cmd, uint32_t arg, uint32_t flags, uint32_t resp[4])
{
    wr(R_SDARG, arg);
    wr(R_SDCMD, (cmd & CMD_CMD_MASK) | flags | CMD_NEW_FLAG);

    /* Synchronous on QEMU; on hardware NEW clears when the command ends. */
    for (uint32_t i = 0; i < POLL_LIMIT; i++) {
        uint32_t v = rd(R_SDCMD);
        if (v & CMD_FAIL_FLAG) return -1;
        if (!(v & CMD_NEW_FLAG)) break;
        if (i == POLL_LIMIT - 1) return -1;
    }
    if (rd(R_SDHSTS) & HSTS_ERRORS) return -1;

    if (resp) {
        resp[0] = rd(R_SDRSP0);
        resp[1] = rd(R_SDRSP0 + 4);
        resp[2] = rd(R_SDRSP0 + 8);
        resp[3] = rd(R_SDRSP0 + 12);
    }
    return 0;
}

static int sd_app_cmd(unsigned cmd, uint32_t arg, uint32_t flags, uint32_t resp[4])
{
    uint32_t r[4];
    if (sd_cmd(55, g_card.rca << 16, R1, r) != 0) return -1;
    return sd_cmd(cmd, arg, flags, resp);
}

/* Bit hi..lo (hi - lo < 32) of a 136-bit R2 response, numbered as in the
 * SD spec (CSD bit 127 = MSB). The SDHOST hands over the raw register
 * bytes big-endian with no CRC byte, RSP3 first: bit k sits at word k>>5
 * (RSP0 = word 0), bit k&31 - the same layout sdhci.c gets from the
 * AM335x MMCHS, which also delivers the response unshifted. */
static uint32_t r2_bits(const uint32_t resp[4], unsigned hi, unsigned lo)
{
    uint32_t v = 0;
    for (unsigned b = hi + 1; b-- > lo; )
        v = (v << 1) | ((resp[b >> 5] >> (b & 31)) & 1u);
    return v;
}

static int64_t csd_sectors(const uint32_t csd[4])
{
    uint32_t structure = r2_bits(csd, 127, 126);
    if (structure == 1) {
        /* CSD v2 (SDHC/SDXC): capacity = (C_SIZE + 1) * 512 KiB */
        uint32_t c_size = r2_bits(csd, 69, 48);
        return ((int64_t)c_size + 1) << 10;
    }
    /* CSD v1 (SDSC): blocks = (C_SIZE + 1) << (C_SIZE_MULT + 2), each
     * 2^READ_BL_LEN bytes. */
    uint32_t c_size = r2_bits(csd, 73, 62);
    uint32_t mult   = r2_bits(csd, 49, 47);
    uint32_t bl_len = r2_bits(csd, 83, 80);
    int64_t bytes = (((int64_t)c_size + 1) << (mult + 2)) << bl_len;
    return bytes >> 9;
}

static int card_identify(void)
{
    uint32_t r[4];
    int v2 = 0;

    g_card.rca = 0;
    g_card.high_capacity = 0;

    (void)sd_cmd(0, 0, R_NONE, NULL);               /* GO_IDLE_STATE     */
    delay_polls(1000);

    /* Power and a slow clock. QEMU ignores both; real hardware wants
     * VDD on and a ~400 kHz ident clock (core 250 MHz / 625). */
    wr(R_SDVDD, 1);
    wr(R_SDCDIV, 624);
    wr(R_SDTOUT, 0xFFFFFFu);
    wr(R_SDHSTS, 0xFFFFFFFFu);                      /* clear status      */
    wr(R_SDHCFG, 0);
    wr(R_SDEDM, 0x110fu);                           /* FIFO thresholds   */

    /* SEND_IF_COND: 2.7-3.6 V, check pattern 0xAA. No answer = v1 card. */
    if (sd_cmd(8, 0x1AA, R7, r) == 0) {
        if ((r[0] & 0xFFF) != 0x1AA) {
            kprintf("[SD]     CMD8 echo mismatch (0x%x)\n", r[0]);
            return -1;
        }
        v2 = 1;
    }

    /* SD_SEND_OP_COND until the card leaves busy (can take up to ~1 s). */
    uint32_t ocr_arg = 0x00FF8000u | (v2 ? (1u << 30) : 0);
    int ready = 0;
    uint32_t r55 = 0, r41 = 0;
    int ret55 = 0, ret41 = 0, tries = 0;
    for (; tries < 2000; tries++) {
        ret55 = sd_cmd(55, g_card.rca << 16, R1, r);
        if (ret55 != 0) break;
        r55 = r[0];
        ret41 = sd_cmd(41, ocr_arg, R3, r);
        if (ret41 != 0) break;
        r41 = r[0];
        if (r[0] & (1u << 31)) {
            ready = 1;
            g_card.high_capacity = v2 && (r[0] & (1u << 30));
            break;
        }
        delay_polls(1000);
    }
    if (!ready) {
        /* Which step failed and what the card said - the difference
         * between a dead host, a cold card and an illegal command. */
        kprintf("[SD]     No card: after %d tries cmd55 ret %d resp 0x%08x, "
                "cmd41 ret %d resp 0x%08x\n",
                tries, ret55, r55, ret41, r41);
        return -1;
    }

    if (sd_cmd(2, 0, R2, r) != 0) return -1;        /* ALL_SEND_CID      */
    if (sd_cmd(3, 0, R6, r) != 0) return -1;        /* SEND_RELATIVE_ADDR*/
    g_card.rca = r[0] >> 16;

    if (sd_cmd(9, g_card.rca << 16, R2, r) != 0) return -1;  /* SEND_CSD */
    g_card.sectors = csd_sectors(r);

    if (sd_cmd(7, g_card.rca << 16, R1B, r) != 0) return -1; /* SELECT   */

    /* 4-bit bus: ACMD6 on the card, the bus-width bit on the host.
     * The model ignores width (it moves bytes), hardware wants it. */
    if (sd_app_cmd(6, 2, R1, r) == 0)
        wr(R_SDHCFG, rd(R_SDHCFG) | SDHCFG_WIDE_EXT_BUS);
    else
        kprintf("[SD]     ACMD6 failed, staying on a 1-bit bus\n");

    if (!g_card.high_capacity)
        (void)sd_cmd(16, SECTOR_BYTES, R1, r);      /* SET_BLOCKLEN      */

    wr(R_SDCDIV, 10);                               /* ~25 MHz for data  */
    return 0;
}

/* One 512-byte block via CMD17/CMD24. The buffer may be unaligned (this
 * kernel runs with the MMU off), so data moves a byte at a time between
 * it and the 32-bit SDDATA FIFO. */
static int sd_block(uint32_t lba, uint8_t *buf, int write)
{
    uint32_t r[4];
    uint32_t addr = g_card.high_capacity ? lba : lba * SECTOR_BYTES;

    wr(R_SDHSTS, 0xFFFFFFFFu);                      /* clear status      */
    wr(R_SDHBCT, SECTOR_BYTES);
    wr(R_SDHBLC, 1);                                /* datacnt = 512     */

    if (!write) {
        if (sd_cmd(17, addr, R1 | CMD_READ_CMD, r) != 0) return -1;
        /* The model refills the FIFO behind every SDDATA read; real
         * hardware raises DATA_FLAG per word. */
        for (uint32_t i = 0; i < SECTOR_BYTES; i += 4) {
            for (uint32_t t = 0; t < POLL_LIMIT; t++)
                if (rd(R_SDHSTS) & HSTS_DATA_FLAG) break;
            uint32_t w = rd(R_SDDATA);
            buf[i]     = (uint8_t)w;
            buf[i + 1] = (uint8_t)(w >> 8);
            buf[i + 2] = (uint8_t)(w >> 16);
            buf[i + 3] = (uint8_t)(w >> 24);
        }
    } else {
        /* Write the command first, then feed the FIFO: SDHOST moves a
         * byte to the card for every word pushed while it owns the bus. */
        if (sd_cmd(24, addr, R1 | CMD_WRITE_CMD, r) != 0) return -1;
        for (uint32_t i = 0; i < SECTOR_BYTES; i += 4) {
            wr(R_SDDATA, (uint32_t)buf[i] | ((uint32_t)buf[i + 1] << 8) |
                         ((uint32_t)buf[i + 2] << 16) | ((uint32_t)buf[i + 3] << 24));
        }
    }

    if (rd(R_SDHSTS) & HSTS_ERRORS) {
        wr(R_SDHSTS, 0xFFFFFFFFu);
        return -1;
    }
    return 0;
}

static int sd_read(blkdev_t *dev, int64_t sector, uint32_t count, void *buf)
{
    (void)dev;
    if (sector < 0 || sector + count > g_card.sectors) return -1;
    uint8_t *p = (uint8_t *)buf;
    for (uint32_t i = 0; i < count; i++, p += SECTOR_BYTES)
        if (sd_block((uint32_t)sector + i, p, 0) != 0) return -1;
    return 0;
}

static int sd_write(blkdev_t *dev, int64_t sector, uint32_t count, const void *buf)
{
    (void)dev;
    if (sector < 0 || sector + count > g_card.sectors) return -1;
    const uint8_t *p = (const uint8_t *)buf;
    for (uint32_t i = 0; i < count; i++, p += SECTOR_BYTES)
        if (sd_block((uint32_t)sector + i, (uint8_t *)p, 1) != 0) return -1;
    return 0;
}

/* Public entry point: rpi_main.c's storage_init calls this instead of
 * sdhci_sd_init(); the rest of the mount dance is shared shape. */

blkdev_t *rpi_sdhost_init(void)
{
    if (card_identify() != 0) return NULL;

    memset(&g_sd_dev, 0, sizeof(g_sd_dev));
    strcpy(g_sd_dev.name, "mmc0");
    g_sd_dev.start_sector = 0;
    g_sd_dev.num_sectors  = g_card.sectors;
    g_sd_dev.sector_size  = SECTOR_BYTES;
    g_sd_dev.read         = sd_read;
    g_sd_dev.write        = sd_write;
    g_sd_dev.driver_data  = &g_card;
    g_sd_dev.flags        = BLKDEV_REMOVABLE;

    if (blkdev_register(&g_sd_dev) != 0) return NULL;

    kprintf("[SD]     mmc0: %s card, RCA 0x%x, %u MB\n",
            g_card.high_capacity ? "SDHC/SDXC" : "SDSC",
            (unsigned)g_card.rca, (unsigned)(g_card.sectors >> 11));
    return &g_sd_dev;
}
