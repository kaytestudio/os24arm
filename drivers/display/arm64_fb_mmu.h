/* drivers/display/arm64_fb_mmu.h - AArch64 MMU setup for the framebuffer
 *
 * Mapping a linear framebuffer as Device-nGnRnE stalls burst pixel writes
 * and alignment-faults on the unaligned accesses inside blitted rows.
 * MAIR index 1 instead carries Normal Non-Cacheable (0x44): store buffers
 * combine the burst writes without polluting the data caches, which is
 * also what keeps the GPU's DMA reads coherent.
 *
 * kernel/src/mmu.c programs MAIR_EL1 with exactly this layout (mmu_init,
 * called on every CPU via smp.c), so page-table entries built here work
 * in the kernel's own tables as they are. PTEs are 4 KB page descriptors
 * with the framebuffer non-executable from both exception levels.
 */

#ifndef DRIVERS_DISPLAY_ARM64_FB_MMU_H
#define DRIVERS_DISPLAY_ARM64_FB_MMU_H

#include "types.h"
#include "hidpi_display.h"

#define MAIR_IDX_DEVICE_NGNRNE 0U /* 0x00: Device-nGnRnE */
#define MAIR_IDX_NORMAL_NC     1U /* 0x44: Normal Non-Cacheable (framebuffer) */
#define MAIR_IDX_NORMAL_WB_WA  2U /* 0xFF: Normal Write-Back */

/* Standalone use: the value mmu_init() writes to MAIR_EL1. */
#define MAIR_EL1_VAL ((0x00ULL << 0) | (0x44ULL << 8) | (0xFFULL << 16))

#define PTE_VALID       (1ULL << 0)
#define PTE_PAGE        (1ULL << 1)   /* [1:0] = 0b11: 4 KB page at level 3 */
#define PTE_AF          (1ULL << 10)  /* access flag: no access faults tracked */
#define PTE_SH_OSH      (2ULL << 8)   /* outer shareable; moot when uncached */
#define PTE_ATTRINDX(i) (((display_u64_t)(i) & 7ULL) << 2)
#define PTE_UXN         (1ULL << 54)  /* never execute from EL0 */
#define PTE_PXN         (1ULL << 53)  /* never execute from EL1 */

/* A framebuffer page: physical address in, attribute-ready descriptor
 * out. The physical mask covers 44 bits, more than QEMU virt or the
 * boards this runs on expose. */
static inline display_u64_t fb_make_4kb_pte(display_u64_t phys_addr)
{
    return (phys_addr & 0x0000FFFFFFFFF000ULL) | PTE_VALID | PTE_PAGE |
           PTE_AF | PTE_SH_OSH | PTE_ATTRINDX(MAIR_IDX_NORMAL_NC) | PTE_UXN | PTE_PXN;
}

/* Barrier + per-page invalidate for [va_start, va_end) after the PTEs
 * land. dsb ishst orders the table writes before the invalidates; the
 * isb on the way out stops instruction fetch ahead of the new map. The
 * fb mappings are global (no nG bit), so the VA-only invalidate finds
 * them under any ASID. */
static inline void arm64_flush_fb_tlb(display_u64_t va_start, display_u64_t va_end)
{
    __asm__ volatile("dsb ishst" ::: "memory");
    for (display_u64_t va = va_start & ~0xFFFULL; va < va_end; va += 0x1000ULL) {
        display_u64_t arg = va >> 12;
        __asm__ volatile("tlbi vae1is, %0" : : "r"(arg) : "memory");
    }
    __asm__ volatile("dsb ish\n\tisb" ::: "memory");
}

#endif /* DRIVERS_DISPLAY_ARM64_FB_MMU_H */
