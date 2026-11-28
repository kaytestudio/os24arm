/* The file system drivers built into the kernel, by their OS/2 IFS names,
 * for the IFS command. They're all linked in; nothing is loaded from
 * CONFIG.SYS. */

#ifndef IFS_LOADER_H
#define IFS_LOADER_H

#include "types.h"
#include "vfs.h"

#define IFS_MAX_DRIVERS 8

int ifs_register_builtin(const char *name, vfs_fs_t *fs_ops);
void ifs_list_drivers(void);

#endif /* IFS_LOADER_H */
