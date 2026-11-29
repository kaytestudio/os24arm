/*
 * The EMX-style UNIXROOT tree. On OS/2, EMX maps Unix paths ("/bin/sh")
 * onto the drive named by UNIXROOT ("D:" gives "D:/bin/sh"). Here the
 * drive is looked up in the mount table when it's needed (unixroot_root),
 * so UNIXROOT=D: follows the stick wherever it's mounted.
 */

#ifndef UNIXROOT_H
#define UNIXROOT_H

/* Default drive for UNIXROOT when CONFIG.SYS has no "SET UNIXROOT=" line. */
#define UNIXROOT_DEFAULT_DRIVE "C:"

/* Scans CONFIG.SYS text (as loaded into memory, NUL-terminated) for
 * "SET UNIXROOT=<drive>" and "SET USER=<name>" lines (case-insensitive)
 * and remembers them for unixroot_drive() / unixroot_create_tree(). Either
 * or both may be absent - UNIXROOT_DEFAULT_DRIVE and "user" are used in
 * that case. Passing NULL resets both to their defaults. */
void unixroot_configure(const char *config_sys_text);

/* The currently configured UNIXROOT drive, e.g. "C:". Always non-NULL;
 * reflects the last unixroot_configure() call, or the default before the
 * first one. */
const char *unixroot_drive(void);

/* Creates the EMX/Unix directory tree (bin, emx, etc, home/<user>, usr/...,
 * tmp, var - see kernel/src/unixroot.c for the exact layout) on the VFS
 * root that UNIXROOT's drive refers to. Safe to call more than once.
 * Returns the number of directories that could not be created (0 means
 * every directory in the tree now exists) - a non-zero count is expected
 * on a read-only-mounted root (e.g. ext4's current mkdir stub). */
int unixroot_create_tree(void);

/* The VFS mount point of UNIXROOT's drive ("/" for C:), or NULL while
 * that drive isn't mounted. */
const char *unixroot_root(void);

/* Linux programs see UNIXROOT as their /: an absolute /usr, /etc, /bin,
 * /var, /home, /lib, /opt, /sbin or /emx path (and kLIBC's /@unixroot/...)
 * is moved onto UNIXROOT's drive, into out. Returns 1 if it did, 0 when
 * the path stays as it is (UNIXROOT is C:, or another path). */
int unixroot_map(const char *in, char *out, __UINT32_TYPE__ size);

/* CONFIG.SYS "SET key=value": copies value into out; 0, or -1 if absent. */
int config_sys_value(const char *config_sys_text, const char *key, char *out, __SIZE_TYPE__ out_size);

#endif /* UNIXROOT_H */
