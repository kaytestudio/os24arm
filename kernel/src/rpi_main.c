#include "os2.h"
#include "keyboard.h"
#include "vfs.h"
#include "blkdev.h"
#include "string.h"
#include "kprintf.h"
#include "mbr.h"
#include "gpt.h"
#include "fat32.h"
#include "ext4.h"
#include "sdhci.h"

/* Memory heap configuration for RPi 3+ */
extern uint8_t _bss_end;
#define HEAP_START  ((uintptr_t)&_bss_end + 0x1000u)
#define HEAP_SIZE   (32u * 1024u * 1024u)   /* 32 MB - RPi has 1GB total */

extern void mem_init(uintptr_t start, size_t size);
extern void scheduler_init(void);
extern void *mem_alloc(size_t size);
extern void stack_protector_reseed(void);

/* Raspberry Pi 3+ Hardware Addresses */

/* BCM2837 Peripheral base */
#ifndef BCM2837_PERI_BASE                   /* (CMake passes it) */
#define BCM2837_PERI_BASE   0x3F000000UL
#endif

/* GPIO */
#define GPIO_BASE           (BCM2837_PERI_BASE + 0x200000)
#define GPFSEL1             ((volatile ULONG *)(GPIO_BASE + 0x04))
#define GPPUD               ((volatile ULONG *)(GPIO_BASE + 0x94))
#define GPPUDCLK0           ((volatile ULONG *)(GPIO_BASE + 0x98))

/* PL011 UART0 */
#define UART0_BASE          (BCM2837_PERI_BASE + 0x201000)
#define UART0_DR            ((volatile ULONG *)(UART0_BASE + 0x00))
#define UART0_FR            ((volatile ULONG *)(UART0_BASE + 0x18))
#define UART0_IBRD          ((volatile ULONG *)(UART0_BASE + 0x24))
#define UART0_FBRD          ((volatile ULONG *)(UART0_BASE + 0x28))
#define UART0_LCRH          ((volatile ULONG *)(UART0_BASE + 0x2C))
#define UART0_CR            ((volatile ULONG *)(UART0_BASE + 0x30))
#define UART0_IMSC          ((volatile ULONG *)(UART0_BASE + 0x38))
#define UART0_ICR           ((volatile ULONG *)(UART0_BASE + 0x44))

/* UART FR bits */
#define UART_FR_TXFF        (1u << 5)
#define UART_FR_RXFE        (1u << 4)

/* Delay function */

static void delay(int count)
{
    volatile int i;
    for (i = 0; i < count; i++)
        __asm__ volatile("nop");
}

/* UART Initialization for RPi */

static void uart_init(void)
{
    /* Disable UART */
    *UART0_CR = 0;
    
    /* Setup GPIO pins 14 and 15 for UART */
    ULONG ra = *GPFSEL1;
    ra &= ~((7 << 12) | (7 << 15));  /* Clear bits for GPIO 14 and 15 */
    ra |= (4 << 12) | (4 << 15);     /* Alt function 0 for UART */
    *GPFSEL1 = ra;
    
    /* Disable pull up/down for pins 14 and 15 */
    *GPPUD = 0;
    delay(150);
    *GPPUDCLK0 = (1 << 14) | (1 << 15);
    delay(150);
    *GPPUDCLK0 = 0;
    
    /* Clear pending interrupts */
    *UART0_ICR = 0x7FF;
    
    /* Set baud rate to 115200 */
    /* UART clock = 48MHz, divisor = 48000000 / (16 * 115200) = 26.041666... */
    /* Integer part = 26, fractional part = 0.041666... * 64 = 2.666... ≈ 3 */
    *UART0_IBRD = 26;
    *UART0_FBRD = 3;
    
    /* Enable FIFO, 8-bit data, no parity, 1 stop bit */
    *UART0_LCRH = (1 << 4) | (3 << 5);
    
    /* Mask all interrupts */
    *UART0_IMSC = 0;
    
    /* Enable UART: transmit, receive, and UART enable */
    *UART0_CR = (1 << 0) | (1 << 8) | (1 << 9);
}

/* Low-level UART helpers */

/* Non-static: kprintf() (kernel/src/kprintf.c) emits through it, and
 * stack_protector.c's __stack_chk_fail reports a smashed stack through
 * uart_puts. */
void uart_putc(char c)
{
    while (*UART0_FR & UART_FR_TXFF)
        ;
    *UART0_DR = (ULONG)c;
}

/* Not static: stack_protector.c's __stack_chk_fail reports a smashed
 * stack through it, so it must be reachable from the whole kernel. */
void uart_puts(const char *s)
{
    while (*s) {
        if (*s == '\n')
            uart_putc('\r');
        uart_putc(*s++);
    }
}

static char uart_getc(void)
{
    while (*UART0_FR & UART_FR_RXFE)
        ;
    return (char)(*UART0_DR & 0xFF);
}

static void uart_puthex(ULONG val)
{
    const char hex[] = "0123456789ABCDEF";
    uart_puts("0x");
    for (int shift = 28; shift >= 0; shift -= 4)
        uart_putc(hex[(val >> shift) & 0xF]);
}

/* String utilities */

static int str_tokenize(char *str, char **tokens, int max_tokens)
{
    int count = 0;
    char *p = str;
    
    while (*p && count < max_tokens) {
        while (*p == ' ' || *p == '\t')
            p++;
        
        if (*p == '\0')
            break;
        
        tokens[count++] = p;
        
        while (*p && *p != ' ' && *p != '\t')
            p++;
        
        if (*p)
            *p++ = '\0';
    }
    
    return count;
}

static void str_toupper(char *s)
{
    while (*s) {
        if (*s >= 'a' && *s <= 'z')
            *s = *s - 'a' + 'A';
        s++;
    }
}

/* Commands */

static void cmd_ver(void)
{
    uart_puts("\r\n");
    uart_puts("OS/2 Warp 4.52 for ARM64, Raspberry Pi 3 (Cortex-A53)\r\n");
    uart_puts("\r\n");
}

static void cmd_help(void)
{
    uart_puts("\r\n");
    uart_puts("  VER    the version\r\n");
    uart_puts("  HELP   this list\r\n");
    uart_puts("  MEM    the memory\r\n");
    uart_puts("  ECHO   print its arguments\r\n");
    uart_puts("  CD     show or change the directory\r\n");
    uart_puts("  DIR    list a directory\r\n");
    uart_puts("  TYPE   show a text file\r\n");
    uart_puts("  COPY   duplicate a file\r\n");
    uart_puts("  DEL    remove a file (RD removes an empty directory)\r\n");
    uart_puts("  REN    rename a file\r\n");
    uart_puts("  MD     make a directory\r\n");
    uart_puts("  EXIT   stop (the CPU waits)\r\n");
    uart_puts("\r\n");
}

static void cmd_mem(void)
{
    uart_puts("\r\n");
    uart_puts("Memory Information:\r\n");
    uart_puts("  Heap start: ");
    uart_puthex(HEAP_START);
    uart_puts("\r\n");
    uart_puts("  Heap size:  ");
    uart_puthex(HEAP_SIZE);
    uart_puts(" (32 MB)\r\n");
    uart_puts("  Total RAM:  1 GB (Raspberry Pi 3+)\r\n");
    uart_puts("\r\n");
}

static void cmd_echo(int argc, char **argv)
{
    uart_puts("\r\n");
    for (int i = 1; i < argc; i++) {
        if (i > 1)
            uart_putc(' ');
        uart_puts(argv[i]);
    }
    uart_puts("\r\n");
}

/* Storage: the card in the SD slot (sdhci.c on the Arasan EMMC), its FAT
 * boot partition
 * as C: and further volumes as \\<partition> - the same shape as
 * beagle_main.c's storage_init, which this was modeled on. The ext4
 * hard-disk partition the SD image ships with mounts as \MMC0P2. */

enum { FS_UNKNOWN, FS_FAT, FS_EXT4 };

/* Identify a volume from its own first sectors, so only the right driver
 * is ever asked to mount it. FAT: a boot sector with a jump instruction,
 * 0x55AA signature and a plausible BPB; ext4: superblock magic 0xEF53 at
 * byte 1024 + 0x38. */
static int detect_fs(blkdev_t *dev)
{
    static uint8_t sec[512] __attribute__((aligned(4)));

    if (blk_read(dev, 0, 1, sec) == 0 &&
        (sec[0] == 0xEB || sec[0] == 0xE9) &&  /* x86 jump            */
        sec[510] == 0x55 && sec[511] == 0xAA &&
        sec[11] == 0x00 && sec[12] == 0x02 &&  /* BPB_BytsPerSec 512  */
        sec[13] != 0 &&                        /* BPB_SecPerClus      */
        (sec[14] | sec[15]) != 0 &&            /* BPB_RsvdSecCnt      */
        sec[16] != 0)                          /* BPB_NumFATs         */
        return FS_FAT;

    if (blk_read(dev, 2, 1, sec) == 0 && sec[0x38] == 0x53 && sec[0x39] == 0xEF)
        return FS_EXT4;

    return FS_UNKNOWN;
}

static void mount_volume(blkdev_t *dev, int *mounted, int *have_fat, int *have_ext4)
{
    char mp[40];
    if (*mounted == 0) {
        strcpy(mp, "/");
    } else {
        mp[0] = '/';
        strncpy(mp + 1, dev->name, sizeof(mp) - 2);
        mp[sizeof(mp) - 1] = '\0';
    }

    int fs = detect_fs(dev);
    int r = -1;
    if (fs == FS_FAT && !*have_fat) {
        fat32_mount_t *m = (fat32_mount_t *)mem_alloc(sizeof(*m));
        if (!m) return;
        memset(m, 0, sizeof(*m));
        m->dev = dev;
        r = vfs_mount(mp, &vfs_fat32_fs, m);
        if (r == VFS_OK) *have_fat = 1;
    } else if (fs == FS_EXT4 && !*have_ext4) {
        r = vfs_mount(mp, ext4_get_fs(), dev);
        if (r == VFS_OK) *have_ext4 = 1;
    } else {
        uart_puts("[SD]     ");
        uart_puts(dev->name);
        uart_puts(": no mountable filesystem\r\n");
        return;
    }

    if (r == VFS_OK) {
        uart_puts("[SD]     ");
        uart_puts(dev->name);
        uart_puts(" mounted at ");
        uart_puts(mp);
        if (*mounted == 0) uart_puts(" (C:)");
        uart_puts("\r\n");
        (*mounted)++;
    }
}

static void storage_init(void)
{
    blkdev_t *sd = sdhci_sd_init();
    if (!sd) {
        uart_puts("[SD]     No SD card found - nothing mounted\r\n");
        return;
    }

    if (mbr_probe(sd) == 0)
        gpt_probe(sd);

    /* The boot partition becomes C: - the MBR "active" FAT partition,
     * else the first FAT partition - then everything else, in order. */
    blkdev_t *parts[8];
    int nparts = 0;
    blkdev_t *dev;
    for (int i = 0; (dev = blkdev_get_by_index(i)) != NULL && nparts < 8; i++)
        if (dev->parent == sd)
            parts[nparts++] = dev;
    if (nparts == 0)                /* unpartitioned "superfloppy" card */
        parts[nparts++] = sd;

    blkdev_t *boot = NULL;
    for (int i = 0; i < nparts && !boot; i++)
        if ((parts[i]->flags & BLKDEV_BOOT) && detect_fs(parts[i]) == FS_FAT)
            boot = parts[i];
    for (int i = 0; i < nparts && !boot; i++)
        if (detect_fs(parts[i]) == FS_FAT)
            boot = parts[i];

    int mounted = 0, have_fat = 0, have_ext4 = 0;
    if (boot)
        mount_volume(boot, &mounted, &have_fat, &have_ext4);
    for (int i = 0; i < nparts; i++)
        if (parts[i] != boot)
            mount_volume(parts[i], &mounted, &have_fat, &have_ext4);

    if (mounted == 0)
        uart_puts("[SD]     No mountable FAT/ext4 volume on the card\r\n");
}

/* The working directory, without the leading slash ("" is the root of
 * C:, which the boot partition is mounted at). */

static char g_cwd[VFS_PATH_MAX] = "";

/* Resolve a command argument against g_cwd into a VFS path ("/..." -
 * the boot FAT is the root). No ".." handling: the prompt says so. */
static void resolve_path(const char *arg, char *out, unsigned out_size)
{
    /* The shell speaks OS/2's backslash: normalize to the VFS's forward
     * slashes first, so "\mmc0p2" is the mount point and not garbage. */
    char norm[VFS_PATH_MAX];
    unsigned i = 0;
    for (; arg[i] != '\0' && i < sizeof(norm) - 1; i++)
        norm[i] = (arg[i] == '\\') ? '/' : arg[i];
    norm[i] = '\0';

    if (norm[0] == '/') {
        strncpy(out, norm, out_size - 1);
        out[out_size - 1] = '\0';
        return;
    }
    strncpy(out, "/", out_size - 1);
    out[out_size - 1] = '\0';
    if (g_cwd[0] != '\0') {
        strncat(out, g_cwd, out_size - strlen(out) - 1);
        strncat(out, "/", out_size - strlen(out) - 1);
    }
    strncat(out, norm, out_size - strlen(out) - 1);
}

static void cmd_dir(int argc, char **argv)
{
    char path[VFS_PATH_MAX];
    if (argc > 1) {
        resolve_path(argv[1], path, sizeof(path));
    } else {
        strncpy(path, "/", sizeof(path) - 1);
        path[sizeof(path) - 1] = '\0';
        if (g_cwd[0] != '\0')
            strncat(path, g_cwd, sizeof(path) - strlen(path) - 1);
    }

    int dfd = vfs_opendir(path);
    if (dfd < 0) {
        uart_puts("\r\nDirectory not found: ");
        uart_puts(path);
        uart_puts("\r\n");
        return;
    }

    uart_puts("\r\n");
    vfs_dirent_t ent;
    int files = 0, dirs = 0;
    while (vfs_readdir(dfd, &ent) == VFS_OK) {
        vfs_stat_t st;
        char full[VFS_PATH_MAX];
        strncpy(full, path, sizeof(full) - 1);
        full[sizeof(full) - 1] = '\0';
        if (full[strlen(full) - 1] != '/')
            strncat(full, "/", sizeof(full) - strlen(full) - 1);
        strncat(full, ent.name, sizeof(full) - strlen(full) - 1);

        if (vfs_stat(full, &st) == VFS_OK && (st.attrs & VFS_ATTR_DIR)) {
            uart_puts("     <DIR>  ");
            uart_puts(ent.name);
            uart_puts("\r\n");
            dirs++;
        } else {
            uart_puts("  ");
            uart_puthex(st.size);
            uart_puts("  ");
            uart_puts(ent.name);
            uart_puts("\r\n");
            files++;
        }
    }
    (void)vfs_closedir(dfd);
    uart_puts("  ");
    uart_puthex(files);
    uart_puts(" file(s), ");
    uart_puthex(dirs);
    uart_puts(" directory(s)\r\n\r\n");
}

static void cmd_type(const char *path_arg)
{
    char path[VFS_PATH_MAX];
    resolve_path(path_arg, path, sizeof(path));

    int fd = vfs_open(path, 0 /* O_RDONLY */);
    if (fd < 0) {
        uart_puts("\r\nFile not found: ");
        uart_puts(path);
        uart_puts("\r\n");
        return;
    }

    uart_puts("\r\n");
    char buf[256];
    int n;
    while ((n = vfs_read(fd, buf, sizeof(buf))) > 0)
        for (int i = 0; i < n; i++)
            uart_putc(buf[i] == '\n' ? '\n' : buf[i]);
    uart_puts("\r\n");
    (void)vfs_close(fd);
}

static void cmd_copy(const char *src_arg, const char *dst_arg)
{
    char src[VFS_PATH_MAX], dst[VFS_PATH_MAX];
    resolve_path(src_arg, src, sizeof(src));
    resolve_path(dst_arg, dst, sizeof(dst));

    int in = vfs_open(src, 0 /* O_RDONLY */);
    if (in < 0) {
        uart_puts("\r\nFile not found: ");
        uart_puts(src);
        uart_puts("\r\n");
        return;
    }
    int out = vfs_open(dst, O_WRONLY | O_CREAT | O_TRUNC);
    if (out < 0) {
        uart_puts("\r\nCannot create: ");
        uart_puts(dst);
        uart_puts("\r\n");
        (void)vfs_close(in);
        return;
    }

    char buf[512];
    int n, total = 0, err = 0;
    while ((n = vfs_read(in, buf, sizeof(buf))) > 0) {
        if (vfs_write(out, buf, (uint32_t)n) != n) {
            err = 1;
            break;
        }
        total += n;
    }
    (void)vfs_close(in);
    (void)vfs_close(out);

    uart_puts("\r\n");
    if (err) {
        uart_puts("Copy failed writing ");
        uart_puts(dst);
        uart_puts("\r\n");
        return;
    }
    uart_puthex((ULONG)total);
    uart_puts(" bytes copied ");
    uart_puts(src);
    uart_puts(" -> ");
    uart_puts(dst);
    uart_puts("\r\n");
}

static void cmd_del(const char *path_arg)
{
    char path[VFS_PATH_MAX];
    resolve_path(path_arg, path, sizeof(path));

    vfs_stat_t st;
    if (vfs_stat(path, &st) != VFS_OK) {
        uart_puts("\r\nFile not found: ");
        uart_puts(path);
        uart_puts("\r\n");
        return;
    }
    /* An empty directory removes like a file: that is RD. */
    int r = vfs_unlink(path);
    uart_puts("\r\n");
    if (r != VFS_OK) {
        uart_puts("Cannot delete ");
        uart_puts(path);
        uart_puts("\r\n");
        return;
    }
    uart_puts("Deleted ");
    uart_puts(path);
    uart_puts("\r\n");
}

static void cmd_ren(const char *from_arg, const char *to_arg)
{
    char from[VFS_PATH_MAX], to[VFS_PATH_MAX];
    resolve_path(from_arg, from, sizeof(from));
    resolve_path(to_arg, to, sizeof(to));

    int r = vfs_rename(from, to);
    uart_puts("\r\n");
    if (r != VFS_OK) {
        uart_puts("Cannot rename ");
        uart_puts(from);
        uart_puts("\r\n");
        return;
    }
    uart_puts(from);
    uart_puts(" -> ");
    uart_puts(to);
    uart_puts("\r\n");
}

static void cmd_md(const char *path_arg)
{
    char path[VFS_PATH_MAX];
    resolve_path(path_arg, path, sizeof(path));

    int r = vfs_mkdir(path);
    uart_puts("\r\n");
    if (r != VFS_OK) {
        uart_puts("Cannot create directory ");
        uart_puts(path);
        uart_puts("\r\n");
        return;
    }
    uart_puts("Directory created ");
    uart_puts(path);
    uart_puts("\r\n");
}

static void cmd_cd(int argc, char **argv)
{
    if (argc < 2) {
        uart_puts("\r\n");
        uart_puts(g_cwd[0] ? g_cwd : "\\");
        uart_puts("\r\n");
        return;
    }

    char path[VFS_PATH_MAX];
    resolve_path(argv[1], path, sizeof(path));

    vfs_stat_t st;
    if (vfs_stat(path, &st) != VFS_OK || !(st.attrs & VFS_ATTR_DIR)) {
        uart_puts("\r\nDirectory not found: ");
        uart_puts(path);
        uart_puts("\r\n");
        return;
    }

    /* A mount point itself ("CD \\mmc0p2") has no name entry of its own;
     * g_cwd keeps the path without the leading slash. */
    strncpy(g_cwd, path + 1, sizeof(g_cwd) - 1);
    g_cwd[sizeof(g_cwd) - 1] = '\0';
}

/* Command dispatcher */

static void execute_command(char *cmdline)
{
    char *argv[16];
    int argc = str_tokenize(cmdline, argv, 16);
    
    if (argc == 0)
        return;
    
    str_toupper(argv[0]);
    
    if (strcmp(argv[0], "VER") == 0) {
        cmd_ver();
    }
    else if (strcmp(argv[0], "HELP") == 0 || strcmp(argv[0], "?") == 0) {
        cmd_help();
    }
    else if (strcmp(argv[0], "MEM") == 0) {
        cmd_mem();
    }
    else if (strcmp(argv[0], "ECHO") == 0) {
        cmd_echo(argc, argv);
    }
    else if (strcmp(argv[0], "DIR") == 0) {
        cmd_dir(argc, argv);
    }
    else if (strcmp(argv[0], "TYPE") == 0) {
        if (argc < 2)
            uart_puts("\r\nUsage: TYPE <file>\r\n");
        else
            cmd_type(argv[1]);
    }
    else if (strcmp(argv[0], "CD") == 0 || strcmp(argv[0], "CHDIR") == 0) {
        cmd_cd(argc, argv);
    }
    else if (strcmp(argv[0], "COPY") == 0) {
        if (argc < 3)
            uart_puts("\r\nUsage: COPY <source> <destination>\r\n");
        else
            cmd_copy(argv[1], argv[2]);
    }
    else if (strcmp(argv[0], "DEL") == 0 || strcmp(argv[0], "ERASE") == 0) {
        if (argc < 2)
            uart_puts("\r\nUsage: DEL <file>\r\n");
        else
            cmd_del(argv[1]);
    }
    else if (strcmp(argv[0], "REN") == 0 || strcmp(argv[0], "RENAME") == 0) {
        if (argc < 3)
            uart_puts("\r\nUsage: REN <old> <new>\r\n");
        else
            cmd_ren(argv[1], argv[2]);
    }
    else if (strcmp(argv[0], "MD") == 0 || strcmp(argv[0], "MKDIR") == 0) {
        if (argc < 2)
            uart_puts("\r\nUsage: MD <directory>\r\n");
        else
            cmd_md(argv[1]);
    }
    else if (strcmp(argv[0], "RD") == 0 || strcmp(argv[0], "RMDIR") == 0) {
        if (argc < 2)
            uart_puts("\r\nUsage: RD <directory>\r\n");
        else
            cmd_del(argv[1]);   /* an empty directory unlinks like a file */
    }
    else if (strcmp(argv[0], "EXIT") == 0) {
        uart_puts("\r\nStopped.\r\n");
        while (1) {
            __asm__ volatile("wfe");
        }
    }
    else {
        uart_puts("\r\nBad command or file name: ");
        uart_puts(argv[0]);
        uart_puts("\r\nType HELP for the commands.\r\n");
    }
}

/* Kernel shell */

static void print_banner(void)
{
    uart_puts("\r\n");
    uart_puts("  ___  ____    ______     _  _  __              \r\n");
    uart_puts(" / _ \\/ ___|  / /___ \\   | || |/ /___ _  __    \r\n");
    uart_puts("| | | \\___ \\ / /  __) |  | || '_// _ \\ \\/ /   \r\n");
    uart_puts("| |_| |___) / /  / __/   |__   _|  __/>  <    \r\n");
    uart_puts(" \\___/|____/_/  |_____|     |_|  \\___/_/\\_\\  \r\n");
    uart_puts("\r\n");
    uart_puts("  OS/2 Warp 4.52 for ARM64, Raspberry Pi 3\r\n\r\n");
}

static void kernel_shell(void)
{
    char buffer[256];
    int pos = 0;
    
    uart_puts("\r\n");
    uart_puts("Type HELP for the commands.\r\n");
    uart_puts("\r\n");
    uart_puts("[C:\\]> ");
    
    while (1) {
        char c = uart_getc();
        
        if (c == '\r' || c == '\n') {
            uart_puts("\r\n");
            
            if (pos > 0) {
                buffer[pos] = '\0';
                execute_command(buffer);
                pos = 0;
            }
            
            uart_puts("[C:\\]> ");
        }
        else if (c == 0x7F || c == 0x08) {
            if (pos > 0) {
                pos--;
                uart_putc('\b');
                uart_putc(' ');
                uart_putc('\b');
            }
        }
        else if (c == 0x03) {
            uart_puts("^C\r\n[C:\\]> ");
            pos = 0;
        }
        else if (c >= 32 && c < 127) {
            if (pos < 255) {
                buffer[pos++] = c;
                uart_putc(c);
            }
        }
    }
}

/* Kernel entry point */

void kernel_main(void)
{
    stack_protector_reseed();
    uart_init();
    
    print_banner();
    
    mem_init(HEAP_START, HEAP_SIZE);
    scheduler_init();
    vfs_init();
    storage_init();
    kernel_shell();
}
