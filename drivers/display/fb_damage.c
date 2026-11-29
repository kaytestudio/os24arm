/* drivers/display/fb_damage.c - dirty-region tracking (see the header) */

#include "fb_damage.h"

bool fb_damage_flush(blit_surface_t *dst, const blit_surface_t *src, fb_damage_t *dmg)
{
    if (!dst || !src || !dmg || !dmg->dirty || !dst->base_virt || !src->base_virt)
        return false;

    blit_copy_rect(dst, dmg->bounds, src, dmg->bounds);
    fb_damage_reset(dmg);
    return true;
}
