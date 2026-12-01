/*
 * tests/vfs_harness.c - the multi-volume layers on the build machine:
 * vfs.c's mount routing and os2_api.c's path resolution (DosResolvePath,
 * the current directory) over two live filesystems - the boot FAT32 as /
 * and the ext4 partition as /mmc0p2, mounted the way storage_init does
 * it on every board kernel. The fixture is a whole mksdcard.py card
 * (--mke2fs), partition table included; mbr_probe registers its parts.
 *
 * scripts/test_vfs_driver.sh compiles this with the kernel's own sources
 * and verifies the final image with the same oracles the boot smokes
 * use: a python FAT walk on p1, debugfs on the extracted p2.
 *
 * Usage: vfs_harness <card.img>
 */

/* pread/pwrite need POSIX declarations when -std=c11 sets __STRICT_ANSI__ */
#define _POSIX_C_SOURCE 200809L

#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "blkdev.h"
#include "vfs.h"
#include "fat32.h"
#include "ext4.h"
#include "mbr.h"
#include "gpt.h"
#include "os2_api.h"

/* uart stubs: kprintf.c's output goes to real stdout */
void uart_putc(char c) { fputc(c, stdout); }
void uart_puts(const char *s) { fputs(s, stdout); }

static int fd;
static int failures;

#define CHECK(cond, what) do { \
    if (cond) printf("ok: %s\n", (what)); \
    else { printf("FAIL: %s\n", (what)); failures++; } \
} while (0)

static int host_blk_read(blkdev_t *dev, int64_t sector, uint32_t count, void *buf)
{
    (void)dev;
    ssize_t n = pread(fd, buf, (size_t)count * 512, (off_t)sector * 512);
    return n == (ssize_t)(count * 512) ? 0 : -1;
}

static int host_blk_write(blkdev_t *dev, int64_t sector, uint32_t count, const void *buf)
{
    (void)dev;
    ssize_t n = pwrite(fd, buf, (size_t)count * 512, (off_t)sector * 512);
    return n == (ssize_t)(count * 512) ? 0 : -1;
}

/* The device registry. blkdev.c's real one drags in blk_init's kernel-only
 * machinery (virtio probe, a ramdisk at a physical address, the AArch64
 * barrier); the harness only needs register-and-look-up. */
static blkdev_t *reg[16];
static int nreg;

int blkdev_register(blkdev_t *dev)
{
    if (nreg >= (int)(sizeof(reg) / sizeof(reg[0]))) return -1;
    reg[nreg++] = dev;
    return 0;
}

blkdev_t *blkdev_get_by_index(int index)
{
    return (index >= 0 && index < nreg) ? reg[index] : NULL;
}

blkdev_t *blkdev_get_by_name(const char *name)
{
    for (int i = 0; i < nreg; i++)
        if (strcmp(reg[i]->name, name) == 0) return reg[i];
    return NULL;
}

static void read_whole(HFILE h, char *buf, size_t size)
{
    uint32_t got = 0;
    buf[0] = '\0';
    DosRead(h, buf, (uint32_t)size - 1, &got);
    buf[got] = '\0';
}

/* DosResolvePath's documented forms, asserted directly - no filesystem
 * involved, this is the resolver's own contract. */
static void resolve_checks(void)
{
    char out[VFS_PATH_MAX];

    DosResolvePath("\\mmc0p2\\HELLO.TXT", out, sizeof(out));
    CHECK(strcmp(out, "/mmc0p2/HELLO.TXT") == 0, "resolve \\mmc0p2\\HELLO.TXT");

    DosResolvePath("DOCS/NOTE.TXT", out, sizeof(out));
    CHECK(strcmp(out, "/DOCS/NOTE.TXT") == 0, "resolve DOCS/NOTE.TXT against /");

    DosResolvePath("\\DOCS\\..\\CONFIG.SYS", out, sizeof(out));
    CHECK(strcmp(out, "/CONFIG.SYS") == 0, "resolve \\DOCS\\..\\CONFIG.SYS");

    DosResolvePath("/", out, sizeof(out));
    CHECK(strcmp(out, "/") == 0, "resolve /");
}

static void run_sequence(void)
{
    HFILE h;
    uint32_t action;
    char buf[512], cwd[VFS_PATH_MAX];
    APIRET rc;

    /* the current directory: where it starts, CD in and out, and what a
     * relative open resolves against afterwards */
    rc = DosQueryCurrentDir(cwd, sizeof(cwd));
    CHECK(rc == NO_ERROR, "DosQueryCurrentDir");
    if (rc == NO_ERROR) {
        CHECK(cwd[0] == '/', "the current directory is absolute");
        printf("     (it is \"%s\")\n", cwd);
    }

    rc = DosSetCurrentDir("DOCS");
    CHECK(rc == NO_ERROR, "DosSetCurrentDir DOCS");
    DosQueryCurrentDir(cwd, sizeof(cwd));
    CHECK(strcmp(cwd, "/DOCS") == 0, "the current directory is now /DOCS");
    rc = DosOpen("NOTE.TXT", &h, &action, 0, 0, 0, 0);
    CHECK(rc == NO_ERROR, "relative DosOpen NOTE.TXT under /DOCS");
    if (rc == NO_ERROR) {
        read_whole(h, buf, sizeof(buf));
        DosClose(h);
        CHECK(strstr(buf, "FAT32 subdirectory") != NULL, "NOTE.TXT readback");
    }

    rc = DosSetCurrentDir("\\");
    CHECK(rc == NO_ERROR, "CD back to the root");
    rc = DosSetCurrentDir("NOPE");
    CHECK(rc == ERROR_PATH_NOT_FOUND, "CD into a missing directory");
    rc = DosSetCurrentDir("README.TXT");
    CHECK(rc == ERROR_PATH_NOT_FOUND, "CD into a file");
    /* cross-volume COPY, both directions */
    rc = DosCopy("README.TXT", "\\mmc0p2\\VFS1.TXT");
    CHECK(rc == NO_ERROR, "COPY README.TXT -> \\mmc0p2\\VFS1.TXT");
    rc = DosOpen("\\mmc0p2\\VFS1.TXT", &h, &action, 0, 0, 0, 0);
    if (rc == NO_ERROR) {
        read_whole(h, buf, sizeof(buf));
        DosClose(h);
        CHECK(strstr(buf, "QEMU RISC-V test card") != NULL, "VFS1.TXT readback on ext4");
    }
    rc = DosCopy("\\mmc0p2\\HELLO.TXT", "VFS2.TXT");
    CHECK(rc == NO_ERROR, "COPY \\mmc0p2\\HELLO.TXT -> VFS2.TXT");
    rc = DosOpen("VFS2.TXT", &h, &action, 0, 0, 0, 0);
    if (rc == NO_ERROR) {
        read_whole(h, buf, sizeof(buf));
        DosClose(h);
        CHECK(strstr(buf, "ext4 partition") != NULL, "VFS2.TXT readback on FAT");
    }

    /* COPY into a directory across the mount point: the target grows the
     * source's basename */
    rc = DosCopy("CONFIG.SYS", "\\mmc0p2");
    CHECK(rc == NO_ERROR, "COPY CONFIG.SYS -> \\mmc0p2");
    rc = DosOpen("\\mmc0p2\\CONFIG.SYS", &h, &action, 0, 0, 0, 0);
    if (rc == NO_ERROR) {
        read_whole(h, buf, sizeof(buf));
        DosClose(h);
        CHECK(strstr(buf, "PROTSHELL") != NULL, "\\mmc0p2\\CONFIG.SYS readback");
    }

    /* cleanup - the walk and debugfs assert these really landed as DELs */
    DosDelete("\\mmc0p2\\VFS1.TXT");
    DosDelete("\\mmc0p2\\CONFIG.SYS");
    rc = DosDelete("VFS2.TXT");
    CHECK(rc == NO_ERROR, "DEL VFS2.TXT");
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: vfs_harness <card.img>\n");
        return 2;
    }

    static char heap[64 * 1024 * 1024];
    extern void mem_init(uintptr_t start, size_t size);
    mem_init((uintptr_t)heap, sizeof(heap));

    fd = open(argv[1], O_RDWR);
    if (fd < 0) { perror(argv[1]); return 2; }

    blkdev_t *sd = calloc(1, sizeof(*sd));
    if (!sd) return 2;
    strcpy(sd->name, "mmc0");
    sd->sector_size = 512;
    sd->num_sectors = lseek(fd, 0, SEEK_END) / 512;
    sd->read = host_blk_read;
    sd->write = host_blk_write;
    blkdev_register(sd);

    /* the partition table, then the boot FAT at / and everything else at
     * /<partition> - beagle_main.c's storage_init, verbatim in spirit */
    if (mbr_probe(sd) == 0)
        gpt_probe(sd);

    blkdev_t *parts[8];
    int nparts = 0;
    blkdev_t *dev;
    for (int i = 0; (dev = blkdev_get_by_index(i)) != NULL && nparts < 8; i++)
        if (dev->parent == sd)
            parts[nparts++] = dev;

    blkdev_t *boot = NULL;
    for (int i = 0; i < nparts && !boot; i++)
        if ((parts[i]->flags & BLKDEV_BOOT)) boot = parts[i];
    if (!boot && nparts > 0) boot = parts[0];

    int mounted = 0;
    for (int i = 0; i < nparts; i++) {
        blkdev_t *p = parts[i];
        char mp[40];
        if (p == boot) strcpy(mp, "/");
        else { mp[0] = '/'; strncpy(mp + 1, p->name, sizeof(mp) - 2); mp[sizeof(mp) - 1] = '\0'; }

        /* tell the volumes apart by their own first sectors, like
         * detect_fs: a FAT boot sector vs the ext4 superblock magic */
        uint8_t sec[512];
        int is_fat = (blk_read(p, 0, 1, sec) == 0 && (sec[0] == 0xEB || sec[0] == 0xE9) &&
                      sec[510] == 0x55 && sec[511] == 0xAA);
        int is_ext4 = (blk_read(p, 2, 1, sec) == 0 && sec[0x38] == 0x53 && sec[0x39] == 0xEF);

        int r = -1;
        if (is_fat && mounted == 0) {
            fat32_mount_t *m = calloc(1, sizeof(*m));
            m->dev = p;
            r = vfs_mount(mp, &vfs_fat32_fs, m);
        } else if (is_ext4) {
            r = vfs_mount(mp, ext4_get_fs(), p);
        }
        printf("mount %s at %s -> %d\n", p->name, mp, r);
        if (r == VFS_OK) mounted++;
    }
    CHECK(mounted == 2, "both volumes mounted");

    resolve_checks();
    run_sequence();

    fsync(fd);
    close(fd);
    printf("vfs: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
