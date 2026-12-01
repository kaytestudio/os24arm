/*
 * tests/hpfs_harness.c - the HPFS driver (fs/hpfs/hpfs.c) - OS/2's own
 * high performance file system - on the build machine, over a fixture
 * volume built by scripts/mkhpfs.py. The sequence runs through the same
 * layers the kernels use (the VFS and the OS/2 API); the oracle is the
 * repo's own checker, scripts/hpfsck.py, which shares no code with the
 * driver it judges.
 *
 * No blkdev.c: the harness mounts the fixture directly; vfs_mount takes
 * the driver's private mount state, and hpfs.c reaches the image through
 * blkdev_t's function pointers, which here are pread/pwrite.
 *
 * Usage: hpfs_harness <image> <expected-snippet>
 * The fixture's CONFIG.SYS must contain <expected-snippet>.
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
#include "hpfs.h"
#include "os2_api.h"

/* uart stubs: kprintf.c's output goes to real stdout */
void uart_putc(char c) { fputc(c, stdout); }
void uart_puts(const char *s) { fputs(s, stdout); }

/* hpfs.c's hpfs_init() walks the device list; the harness mounts its one
 * fixture directly and never calls it, but the linker wants the symbols. */
blkdev_t *blkdev_get_by_index(int index) { (void)index; return NULL; }
blkdev_t *blkdev_get_by_name(const char *name) { (void)name; return NULL; }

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

    /* reads, including the subdirectory file */
    rc = DosOpen("CONFIG.SYS", &h, &action, 0, 0, 0, 0);
    CHECK(rc == NO_ERROR, "DosOpen CONFIG.SYS");
    if (rc == NO_ERROR) {
        read_whole(h, buf, sizeof(buf));
        DosClose(h);
        CHECK(strstr(buf, snippet) != NULL, "CONFIG.SYS contains the snippet");
    }
    rc = DosOpen("DOCS\\NOTE.TXT", &h, &action, 0, 0, 0, 0);
    CHECK(rc == NO_ERROR, "DosOpen DOCS\\NOTE.TXT");
    if (rc == NO_ERROR) {
        read_whole(h, buf, sizeof(buf));
        DosClose(h);
        CHECK(strstr(buf, "subdirectory") != NULL, "NOTE.TXT readback");
    }

    /* COPY inside the volume, read back */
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
    if (argc < 3) {
        fprintf(stderr, "usage: hpfs_harness <image> <expected-snippet>\n");
        return 2;
    }

    static char heap[64 * 1024 * 1024];
    extern void mem_init(uintptr_t start, size_t size);
    mem_init((uintptr_t)heap, sizeof(heap));

    fd = open(argv[1], O_RDWR);
    if (fd < 0) { perror(argv[1]); return 2; }

    blkdev_t *dev = calloc(1, sizeof(*dev));
    if (!dev) return 2;
    strcpy(dev->name, "hpfs0");
    dev->sector_size = 512;
    dev->num_sectors = lseek(fd, 0, SEEK_END) / 512;
    dev->read = host_blk_read;
    dev->write = host_blk_write;

    hpfs_mount_t *m = calloc(1, sizeof(*m));
    if (!m) return 2;
    m->dev = dev;
    m->rw = 1;                      /* the fixture is a clean volume */
    int r = vfs_mount("/", &vfs_hpfs_fs, m);
    if (r != VFS_OK) { printf("FAIL: mount -> %d\n", r); return 1; }

    run_sequence(argv[2]);

    /* a clean unmount clears the spareblock's dirty bit, so the checker
     * sees a volume that was properly shut down */
    extern int vfs_unmount(const char *mountpoint);
    int ur = vfs_unmount("/");
    CHECK(ur == VFS_OK, "clean unmount");

    fsync(fd);
    close(fd);
    printf("hpfs: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
