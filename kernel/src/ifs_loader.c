#include "ifs_loader.h"
#include "kio.h"
#include "uart.h"

static struct {
    const char *name;
    vfs_fs_t *fs_ops;
} ifs_drivers[IFS_MAX_DRIVERS];

static int ifs_count;

int ifs_register_builtin(const char *name, vfs_fs_t *fs_ops)
{
    if (ifs_count >= IFS_MAX_DRIVERS || !name || !fs_ops) {
        uart_puts("[IFS]    can't register a file system driver\r\n");
        return -1;
    }
    ifs_drivers[ifs_count].name = name;
    ifs_drivers[ifs_count].fs_ops = fs_ops;
    ifs_count++;
    return 0;
}

void ifs_list_drivers(void)
{
    kprintf("Installed file systems:\n");
    for (int i = 0; i < ifs_count; i++)
        kprintf("  %s\n", ifs_drivers[i].name);
}
