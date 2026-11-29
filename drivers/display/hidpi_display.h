/* drivers/display/hidpi_display.h - HiDPI metrics: DPI and scale factors
 *
 * Computes horizontal/vertical DPI from the pixel resolution and the
 * panel's physical millimeter dimensions, then derives integer and
 * 0.25-snapped fractional scale factors against the 96 DPI baseline.
 * Freestanding C11, no heap: the mode comes in by pointer, the metrics
 * go out through it.
 */

#ifndef DRIVERS_DISPLAY_HIDPI_DISPLAY_H
#define DRIVERS_DISPLAY_HIDPI_DISPLAY_H

#include "types.h"

/* 64-bit physical addresses. types.h has no uint64_t and the kernel's
 * other headers define it differently (os2.h: unsigned long), so the
 * display driver uses its own alias instead of the bare name. On AArch64
 * both are 64 bits. */
typedef __UINT64_TYPE__ display_u64_t;

#define MM_PER_INCH  25.4
#define BASELINE_DPI 96.0

/* One display mode: what the firmware handoff (gop_hook.h, simplefb.h)
 * or a real display driver produces. width_mm/height_mm are the panel's
 * physical size, from EDID or the board; 0 means unknown (then apply
 * hidpi_96dpi_fallback, see below). */
typedef struct {
    uint32_t width_px, height_px, stride_bytes;
    uint32_t width_mm, height_mm;
    display_u64_t framebuffer_addr;
} display_mode_t;

typedef struct {
    double dpi_x, dpi_y;
    uint32_t integer_scale;
    double fractional_scale;
    uint32_t logical_width, logical_height;
} hidpi_metrics_t;

/* False when the mode is missing or its pixel/mm sizes are zero. The
 * fractional scale is snapped to 0.25 steps (1.0, 1.25, 1.5, ...) and
 * never below 1.0: shrinking a UI below its design size turns hairline
 * seams into overlapping tiles. */
bool hidpi_compute_metrics(const display_mode_t *mode, hidpi_metrics_t *out);

/* Fallback for panels whose size is unknown (QEMU's virtio-gpu/ramfb
 * report no EDID): synthesize width_mm/height_mm from the pixel size at
 * the 96 DPI baseline, so the metrics compute to an exact scale of 1. */
void hidpi_96dpi_fallback(display_mode_t *mode);

/* Where the panel size in the metrics came from. */
typedef enum {
    HIDPI_SOURCE_MODE_MM = 0,   /* the mode carried a size (real driver) */
    HIDPI_SOURCE_EDID,          /* the base block below parsed to one */
    HIDPI_SOURCE_96DPI_FALLBACK /* no size anywhere: 96 DPI baseline */
} hidpi_source_t;

/* The usual bring-up in one call: fill `mode` with the pixel size
 * (optionally the mm size too, which wins over EDID), pass the EDID base
 * block when the display served one (NULL otherwise; 128 bytes,
 * edid.h's EDID_BLOCK_SIZE, checksum-validated here), and get the
 * metrics plus where the panel size came from. False when the mode has
 * no pixel size. */
bool hidpi_metrics_for_display(display_mode_t *mode,
                               const uint8_t *edid_base_block,
                               hidpi_metrics_t *out, hidpi_source_t *source);

#endif /* DRIVERS_DISPLAY_HIDPI_DISPLAY_H */
