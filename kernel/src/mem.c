/* The kernel heap: a fixed region (main.c's HEAP_SIZE), handed out from
 * the bottom up and reused once freed.
 *
 * Each block has a 16-byte header: its size and a tag. Blocks up to
 * 64 KB are rounded up to a power of two, and freed ones wait on a list
 * per size for the next request of that size; bigger ones are kept at
 * their own size on one list, taken first-fit. Nothing is split or
 * merged: the heap's users allocate the same few sizes over and over
 * (file system scratch blocks, open files, directory handles), which
 * this reuses without fragmenting.
 *
 * A double free, or freeing a pointer that isn't from here, is reported
 * and ignored rather than corrupting the lists. All callers hold the big
 * kernel lock (smp.c), so there's no locking here. */

#include "types.h"
#include "kprintf.h"

#define HDR        16u
#define TAG_USED   0x55534544u          /* "USED" */
#define TAG_FREE   0x46524545u          /* "FREE" */
#define MIN_SHIFT  4                    /* smallest block: 16 bytes */
#define MAX_SHIFT  16                   /* largest power-of-two block: 64 KB */
#define NCLASS     (MAX_SHIFT - MIN_SHIFT + 1)

typedef struct block {
    size_t   size;                      /* usable bytes after the header */
    uint32_t tag;
    uint32_t pad;
} block_t;

/* A free block's first word (after the header) links the list. */
#define NEXT(b) (*(block_t **)((uint8_t *)(b) + HDR))

static uintptr_t heap_start, heap_current, heap_end;
static block_t  *free_small[NCLASS];
static block_t  *free_large;
static size_t    in_use;                /* bytes in live blocks, headers too */

void mem_init(uintptr_t start, size_t size)
{
    heap_start = (start + 15) & ~(uintptr_t)15;
    heap_current = heap_start;
    heap_end = start + size;
}

static int size_class(size_t size)
{
    int c = 0;
    while (((size_t)1 << (c + MIN_SHIFT)) < size) c++;
    return c;
}

void *mem_alloc(size_t size)
{
    if (size == 0) size = 1;
    block_t *b = 0;
    if (size <= ((size_t)1 << MAX_SHIFT)) {
        int c = size_class(size);
        size = (size_t)1 << (c + MIN_SHIFT);
        if ((b = free_small[c]) != 0) free_small[c] = NEXT(b);
    } else {
        size = (size + 15) & ~(size_t)15;
        for (block_t **p = &free_large; *p; p = &NEXT(*p))
            if ((*p)->size >= size) {
                b = *p;
                *p = NEXT(b);
                break;
            }
    }
    if (!b) {
        /* SCTLR_EL1.A (alignment checking) is on, so every block starts
         * 16-aligned: heap_start is, and sizes are multiples of 16. */
        if (heap_current + HDR + size > heap_end) return 0;
        b = (block_t *)heap_current;
        b->size = size;
        heap_current += HDR + size;
    }
    b->tag = TAG_USED;
    in_use += HDR + b->size;
    return (uint8_t *)b + HDR;
}

void mem_free(void *ptr)
{
    if (!ptr) return;
    uintptr_t a = (uintptr_t)ptr;
    block_t *b = (block_t *)(a - HDR);
    int ours = a >= heap_start + HDR && a < heap_current && !(a & 15);
    if (!ours || b->tag != TAG_USED) {
        kprintf("[MEM] free of %p ignored: %s\n", ptr,
                ours && b->tag == TAG_FREE ? "already freed" : "not from the heap");
        return;
    }
    b->tag = TAG_FREE;
    in_use -= HDR + b->size;
    if (b->size <= ((size_t)1 << MAX_SHIFT)) {
        int c = size_class(b->size);
        NEXT(b) = free_small[c];
        free_small[c] = b;
    } else {
        NEXT(b) = free_large;
        free_large = b;
    }
}

/* used: bytes in live blocks; total: the region's size. */
void mem_get_stats(uintptr_t *used, uintptr_t *total)
{
    if (used)  *used = in_use;
    if (total) *total = heap_end - heap_start;
}
