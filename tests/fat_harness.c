/*
 * tests/fat_harness.c - the FAT driver (kernel/src/fat32.c), the VFS and
 * the OS/2 API on the build machine, over a fixture image built by the
 * repo's own builders: scripts/mkfat_image.py (FAT16) or mksdcard.py's
 * build_fat32 (FAT32). scripts/test_fat_driver.sh compiles this with the
 * driver's own sources and verifies the final image with a python FAT
 * walk - the same oracle the boot smokes use on CI.
 *
 * No blkdev.c: vfs_mount takes the driver's private mount state directly,
 * and fat32.c reaches the image through blkdev_t's function pointers,
 * which here are pread/pwrite on the fixture file.
 *
 * Usage: fat_harness <image> <expected-snippet> <label>
 * The fixture's CONFIG.SYS must contain <expected-snippet>; the walk
 * checks what survives the sequence below: CONFIG.SYS untouched,
 * MOVED.SYS carrying its content, and everything deleted really gone.
 */

/* pread/pwrite need POSIX declarations when -std=c11 sets __STRICT_ANSI__
 * (the same trick test_ext4_driver.sh's harness uses). */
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

/* fat32.c's fat32_init() looks devices up by name (its BOOT/"C" mounting
 * path, kernel-main territory); the harness mounts the fixture directly
 * and never calls it, but the linker still wants the symbol. */
blkdev_t *blkdev_get_by_name(const char *name)
{
    (void)name;
    return NULL;
}

static void read_whole(HFILE h, char *buf, size_t size)
{
    uint32_t got = 0;
    buf[0] = '\0';
    DosRead(h, buf, (uint32_t)size - 1, &got);
    buf[got] = '\0';
}

static void run_sequence(const char *snippet)
{
    HFILE h;
    uint32_t action;
    char buf[512];
    APIRET rc;

    /* reads */
    rc = DosOpen("CONFIG.SYS", &h, &action, 0, 0, 0, 0);
    CHECK(rc == NO_ERROR, "DosOpen CONFIG.SYS");
    if (rc == NO_ERROR) {
        read_whole(h, buf, sizeof(buf));
        DosClose(h);
        CHECK(strstr(buf, snippet) != NULL, "CONFIG.SYS contains the snippet");
    }

    /* COPY inside C:, read back */
    rc = DosCopy("CONFIG.SYS", "COPY1.SYS");
    CHECK(rc == NO_ERROR, "DosCopy CONFIG.SYS -> COPY1.SYS");
    rc = DosOpen("COPY1.SYS", &h, &action, 0, 0, 0, 0);
    if (rc == NO_ERROR) {
        read_whole(h, buf, sizeof(buf));
        DosClose(h);
        CHECK(strstr(buf, snippet) != NULL, "COPY1.SYS readback");
    }

    /* COPY + REN: the content must follow the new name, the old name gone */
    DosCopy("CONFIG.SYS", "COPY2.SYS");
    rc = DosMove("COPY2.SYS", "MOVED.SYS");
    CHECK(rc == NO_ERROR, "DosMove COPY2.SYS -> MOVED.SYS");
    rc = DosOpen("MOVED.SYS", &h, &action, 0, 0, 0, 0);
    if (rc == NO_ERROR) {
        read_whole(h, buf, sizeof(buf));
        DosClose(h);
        CHECK(strstr(buf, snippet) != NULL, "MOVED.SYS readback after REN");
    }
    rc = DosOpen("COPY2.SYS", &h, &action, 0, 0, 0, 0);
    CHECK(rc == ERROR_FILE_NOT_FOUND, "the pre-REN name no longer opens");

    /* DEL: the file must stop opening */
    rc = DosDelete("COPY1.SYS");
    CHECK(rc == NO_ERROR, "DosDelete COPY1.SYS");
    rc = DosOpen("COPY1.SYS", &h, &action, 0, 0, 0, 0);
    CHECK(rc == ERROR_FILE_NOT_FOUND, "the deleted file no longer opens");

    /* MD / copy-into-directory (the basename rule) / RD */
    rc = DosCreateDir("WORK");
    CHECK(rc == NO_ERROR, "DosCreateDir WORK");
    rc = DosCopy("CONFIG.SYS", "WORK\\INSIDE.TXT");
    CHECK(rc == NO_ERROR, "DosCopy CONFIG.SYS -> WORK\\INSIDE.TXT");
    rc = DosOpen("WORK\\INSIDE.TXT", &h, &action, 0, 0, 0, 0);
    if (rc == NO_ERROR) {
        read_whole(h, buf, sizeof(buf));
        DosClose(h);
        CHECK(strstr(buf, snippet) != NULL, "WORK\\INSIDE.TXT readback");
    }
    DosDelete("WORK\\INSIDE.TXT");
    rc = DosDeleteDir("WORK");
    CHECK(rc == NO_ERROR, "DosDeleteDir WORK");

    /* the API's error mapping, not just its happy path */
    rc = DosDelete("NOPE.TXT");
    CHECK(rc == ERROR_FILE_NOT_FOUND, "DosDelete of a missing file -> ERROR_FILE_NOT_FOUND");
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage: fat_harness <image> <expected-snippet> <label>\n");
        return 2;
    }

    static char heap[64 * 1024 * 1024];
    extern void mem_init(uintptr_t start, size_t size);
    mem_init((uintptr_t)heap, sizeof(heap));

    fd = open(argv[1], O_RDWR);
    if (fd < 0) { perror(argv[1]); return 2; }

    blkdev_t *dev = calloc(1, sizeof(*dev));
    if (!dev) return 2;
    strcpy(dev->name, "fat0");
    dev->sector_size = 512;
    dev->num_sectors = lseek(fd, 0, SEEK_END) / 512;
    dev->read = host_blk_read;
    dev->write = host_blk_write;

    fat32_mount_t *m = calloc(1, sizeof(*m));
    if (!m) return 2;
    m->dev = dev;
    int r = vfs_mount("/", &vfs_fat32_fs, m);
    if (r != VFS_OK) { printf("FAIL: mount -> %d\n", r); return 1; }

    run_sequence(argv[2]);

    fsync(fd);
    close(fd);
    printf("%s: %d failure(s)\n", argv[3], failures);
    return failures ? 1 : 0;
}
