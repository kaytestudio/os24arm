/* Block devices (kernel/src/blkdev.c): virtio-blk disks, USB sticks, SD
 * cards and their partitions. */

#ifndef FS_BLKDEV_H
#define FS_BLKDEV_H

#include "types.h"

struct blkdev;
typedef struct blkdev blkdev_t;

/* Both return 0 or -1. A partition's sector numbers are its own:
 * blk_read()/blk_write() check them against its size, then add
 * start_sector before calling these (which a partition shares with its
 * disk). */
typedef int (*blkdev_read_fn)(blkdev_t *dev, int64_t sector, uint32_t count, void *buf);
typedef int (*blkdev_write_fn)(blkdev_t *dev, int64_t sector, uint32_t count, const void *buf);

struct blkdev {
    char name[32];                /* "disk0", "disk0p2", "usb0p1", "mmc0", ... */

    int64_t start_sector;         /* on the parent; 0 for a whole disk */
    int64_t num_sectors;
    uint32_t sector_size;         /* in bytes, 512 so far */

    blkdev_read_fn  read;
    blkdev_write_fn write;

    blkdev_t *parent;             /* the disk a partition is on; NULL for a disk */
    void *driver_data;
    uint32_t flags;               /* BLKDEV_* */
};

#define BLKDEV_READONLY   (1 << 0)
#define BLKDEV_REMOVABLE  (1 << 1)
#define BLKDEV_PARTITION  (1 << 2)
#define BLKDEV_BOOT       (1 << 3)   /* MBR "active" partition (boot flag 0x80) */

void blk_init(void);

int blkdev_register(blkdev_t *dev);
int blkdev_unregister(blkdev_t *dev);   /* + its partitions; 0 if found */

/* Called for each device blkdev_unregister() removes (e.g. to unmount
 * filesystems on a USB stick that was pulled). One hook; NULL clears it. */
typedef void (*blkdev_remove_fn)(blkdev_t *dev);
void blkdev_set_remove_hook(blkdev_remove_fn fn);

blkdev_t *blkdev_get_by_name(const char *name);

/* The index'th device in registration order, or NULL past the end: for
 * walking every device, e.g. a disk's partitions. */
blkdev_t *blkdev_get_by_index(int index);

int64_t blk_bytes(blkdev_t *dev);

static inline int blk_read(blkdev_t *dev, int64_t sector, uint32_t count, void *buf)
{
    if (!dev || !dev->read) return -1;
    if (sector < 0 || sector + count > dev->num_sectors) return -1;
    if (dev->parent) sector += dev->start_sector;
    return dev->read(dev, sector, count, buf);
}

static inline int blk_write(blkdev_t *dev, int64_t sector, uint32_t count, const void *buf)
{
    if (!dev || !dev->write) return -1;
    if (dev->flags & BLKDEV_READONLY) return -1;
    if (sector < 0 || sector + count > dev->num_sectors) return -1;
    if (dev->parent) sector += dev->start_sector;
    return dev->write(dev, sector, count, buf);
}

#endif /* FS_BLKDEV_H */
