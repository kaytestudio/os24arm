/* drivers/display/hidpi_display.c - HiDPI metrics: DPI and scale factors */

#include "hidpi_display.h"

bool hidpi_compute_metrics(const display_mode_t *mode, hidpi_metrics_t *out)
{
    if (!mode || !out || !mode->width_px || !mode->height_px ||
        !mode->width_mm || !mode->height_mm)
        return false;

    out->dpi_x = (double)mode->width_px / ((double)mode->width_mm / MM_PER_INCH);
    out->dpi_y = (double)mode->height_px / ((double)mode->height_mm / MM_PER_INCH);

    /* The average of the two axes keeps non-square pixels from doubling
     * the scale; below the baseline we clamp instead of shrinking. */
    double raw = 0.5 * (out->dpi_x + out->dpi_y) / BASELINE_DPI;
    if (raw < 1.0)
        raw = 1.0;

    /* Snap to 0.25 steps: every step below that shows up as a wobble in
     * rounded window corners. */
    out->fractional_scale = (double)((uint32_t)(raw * 4.0 + 0.5)) / 4.0;
    if (out->fractional_scale < 1.0)
        out->fractional_scale = 1.0;

    out->integer_scale = (uint32_t)(raw + 0.5);
    if (out->integer_scale < 1U)
        out->integer_scale = 1U;

    out->logical_width  = (uint32_t)((double)mode->width_px / out->fractional_scale);
    out->logical_height = (uint32_t)((double)mode->height_px / out->fractional_scale);
    return true;
}

void hidpi_96dpi_fallback(display_mode_t *mode)
{
    if (!mode || !mode->width_px || !mode->height_px)
        return;

    /* mm = px * 25.4 / 96, in fixed point (254/960, +0.5 rounding). */
    mode->width_mm  = (uint32_t)(((display_u64_t)mode->width_px  * 254U + 480U) / 960U);
    mode->height_mm = (uint32_t)(((display_u64_t)mode->height_px * 254U + 480U) / 960U);
}
