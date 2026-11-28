/*
 * kernel/src/vfs.c  —  Virtual File System layer
 *
 * Sits between userspace (CLI, BASIC) and filesystem drivers (FAT32).
 * Manages mount points, file descriptors, and dispatches to fs ops.
 */

#include "vfs.h"
#include "kio.h"
#include "uart.h"  /*** @brief uart.h **/

/* Mount table */

static vfs_mount_t mounts[VFS_MAX_MOUNTS];
static int         mount_count = 0;

/* File / dir descriptor tables */

static vfs_file_t files[VFS_MAX_FILES];
static vfs_dir_t  dirs [VFS_MAX_DIRS];

/* Internal helpers */

/* Mountpoints match case-insensitively, as OS/2 paths do ("\usb" and
 * "\USB" are the same drive); what's below the mountpoint is passed to
 * the filesystem unchanged. */
static int mp_prefix(const char *path, const char *mp, int n)
{
    for (int i = 0; i < n; i++) {
        char a = path[i], b = mp[i];
        if (a >= 'a' && a <= 'z') a = (char)(a - 32);
        if (b >= 'a' && b <= 'z') b = (char)(b - 32);
        if (a != b) return 1;
    }
    return 0;
}

/* Find the best-matching mount for a path.
   "C:/FOO" matches mount "C:", "/" matches mount "/".
   Returns NULL if none. */
static vfs_mount_t *find_mount(const char *path)
{
    vfs_mount_t *best = NULL;
    int          best_len = -1;

    for (int i = 0; i < mount_count; i++) {
        if (!mounts[i].fs) continue;                  /* free slot */
        const char *mp  = mounts[i].mountpoint;
        int         mpl = kstrlen(mp);

        /* Match the mountpoint prefix */
        if (mp_prefix(path, mp, mpl) != 0) continue;

        /* Root mount "/" matches any absolute path: the leading slash IS
         * the separator, so there's no boundary character left to check
         * (unlike "C:", where the next char must still be '/' or ':'). */
        if (!(mpl == 1 && mp[0] == '/')) {
            char next = path[mpl];
            if (next != '\0' && next != '/' && next != ':' && next != '\\')
                continue;
        }

        if (mpl > best_len) { best = &mounts[i]; best_len = mpl; }
    }
    return best;
}

/* Strip the mountpoint prefix from a path, returning the relative path.
   "C:/FOO/BAR" with mount "C:" → "/FOO/BAR" */
static const char *relative_path(vfs_mount_t *mnt, const char *path)
{
    int mpl = kstrlen(mnt->mountpoint);
    path += mpl;
    /* skip a trailing ':' used in DOS-style paths */
    if (*path == ':') path++;
    if (*path == '\0') return "/";
    return path;
}

/* Allocate a file descriptor */
static int alloc_fd(void)
{
    for (int i = 0; i < VFS_MAX_FILES; i++) {
        if (!files[i].used) return i;
    }
    return VFS_ERR_NOSPACE;
}

/* Allocate a directory descriptor (offset into dirs[], returned as dfd = fd + VFS_MAX_FILES) */
static int alloc_dfd(void)
{
    for (int i = 0; i < VFS_MAX_DIRS; i++) {
        if (!dirs[i].used) return i;
    }
    return VFS_ERR_NOSPACE;
}

/* Public API */

void vfs_init(void)
{

    // The tables are zeroed in BSS; reset the active mount count.
    mount_count = 0;

}
/* Mount management */

/* Slots never move once used: open files and directories keep pointers to
 * their mount (files[].mnt, dirs[].mnt), so unmounting frees a slot in
 * place and mounting reuses the first free one. */
/* Set around mounts the user didn't ask for (the programs' /tmp). */
int vfs_quiet;

int vfs_mount(const char *mountpoint, vfs_fs_t *fs, void *fs_priv)
{
    int slot = -1;
    for (int i = 0; i < mount_count; i++) {
        if (!mounts[i].fs) { if (slot < 0) slot = i; continue; }
        if (kstrcmp(mounts[i].mountpoint, mountpoint) == 0) return VFS_ERR_INVAL;
    }
    if (slot < 0) {
        if (mount_count >= VFS_MAX_MOUNTS) return VFS_ERR_NOSPACE;
        slot = mount_count;
    }

    vfs_mount_t *mnt = &mounts[slot];
    kstrncpy(mnt->mountpoint, mountpoint, VFS_PATH_MAX);
    mnt->fs   = fs;
    mnt->priv = fs_priv;
    mnt->quiet = vfs_quiet;

    int r = fs->mount(mnt);
    if (r != VFS_OK) {
        kmemset(mnt, 0, sizeof(*mnt));
        kprintf("[VFS]  Mount '%s' failed: %d\n", mountpoint, r);
        return r;
    }

    if (slot == mount_count) mount_count++;
    if (!vfs_quiet) kprintf("[VFS]  Mounted '%s' as '%s'\n", fs->name, mountpoint);
    return VFS_OK;
}

static int mount_busy(const vfs_mount_t *m)
{
    for (int f = 0; f < VFS_MAX_FILES; f++)
        if (files[f].used && files[f].mnt == m) return 1;
    for (int d = 0; d < VFS_MAX_DIRS; d++)
        if (dirs[d].used && dirs[d].mnt == m) return 1;
    return 0;
}

int vfs_unmount(const char *mountpoint)
{
    for (int i = 0; i < mount_count; i++) {
        if (!mounts[i].fs || kstrcmp(mounts[i].mountpoint, mountpoint) != 0)
            continue;
        vfs_mount_t *m = &mounts[i];
        if (mount_busy(m)) return VFS_ERR_BUSY;
        if (m->alias_of) {                            /* a JOIN: the volume stays */
            kmemset(m, 0, sizeof(*m));
            return VFS_OK;
        }
        for (int j = 0; j < mount_count; j++)         /* its JOINs go first */
            if (mounts[j].alias_of == m && mount_busy(&mounts[j])) return VFS_ERR_BUSY;
        for (int j = 0; j < mount_count; j++)
            if (mounts[j].alias_of == m) kmemset(&mounts[j], 0, sizeof(mounts[j]));
        if (m->fs->unmount) m->fs->unmount(m);
        kmemset(m, 0, sizeof(*m));                    /* free in place */
        return VFS_OK;
    }
    return VFS_ERR_NOMOUNT;
}

int vfs_join(const char *mountpoint, const char *path)
{
    vfs_mount_t *target = 0;
    int slot = -1;
    for (int i = 0; i < mount_count; i++) {
        if (!mounts[i].fs) { if (slot < 0) slot = i; continue; }
        if (kstrcmp(mounts[i].mountpoint, path) == 0) return VFS_ERR_INVAL;
        if (!mounts[i].alias_of && kstrcmp(mounts[i].mountpoint, mountpoint) == 0)
            target = &mounts[i];
    }
    if (!target) return VFS_ERR_NOMOUNT;
    /* not "/" or a path inside the volume itself: it would contain itself */
    if (mountpoint[0] == '/' && !mountpoint[1]) return VFS_ERR_INVAL;
    int n = kstrlen(mountpoint);
    if (mp_prefix(path, mountpoint, n) == 0 && (path[n] == '/' || !path[n]))
        return VFS_ERR_INVAL;
    if (slot < 0) {
        if (mount_count >= VFS_MAX_MOUNTS) return VFS_ERR_NOSPACE;
        slot = mount_count++;
    }
    vfs_mount_t *m = &mounts[slot];
    kstrncpy(m->mountpoint, path, VFS_PATH_MAX);
    m->fs = target->fs;
    m->priv = target->priv;
    m->alias_of = target;
    return VFS_OK;
}

const char *vfs_mount_join_target(int index)
{
    int n = 0;
    for (int i = 0; i < mount_count; i++) {
        if (!mounts[i].fs) continue;
        if (n++ == index) return mounts[i].alias_of ? mounts[i].alias_of->mountpoint : 0;
    }
    return 0;
}

int vfs_mount_quiet(int index)
{
    int n = 0;
    for (int i = 0; i < mount_count; i++) {
        if (!mounts[i].fs) continue;
        if (n++ == index) return mounts[i].quiet || mounts[i].alias_of;   /* (a JOIN isn't a drive) */
    }
    return 0;
}

int vfs_mount_info(int index, const char **mountpoint, const char **fsname)
{
    int n = 0;
    for (int i = 0; i < mount_count; i++) {
        if (!mounts[i].fs) continue;
        if (n++ == index) {
            if (mountpoint) *mountpoint = mounts[i].mountpoint;
            if (fsname)     *fsname     = mounts[i].fs->name;
            return VFS_OK;
        }
    }
    return VFS_ERR_NOMOUNT;
}

/* File operations */

int vfs_open(const char *path, int flags)
{
    vfs_mount_t *mnt = find_mount(path);
    if (!mnt) return VFS_ERR_NOMOUNT;

    int fd = alloc_fd();
    if (fd < 0) return fd;

    void *fpriv = NULL;
    int r = mnt->fs->open(mnt, relative_path(mnt, path), flags, &fpriv);
    if (r != VFS_OK) return r;

    files[fd].used  = true;
    files[fd].mnt   = mnt;
    files[fd].fpriv = fpriv;
    files[fd].flags = flags;
    files[fd].pos   = 0;
    return fd;
}

int vfs_close(int fd)
{
    if (fd < 0 || fd >= VFS_MAX_FILES || !files[fd].used) return VFS_ERR_BADFD;
    int r = files[fd].mnt->fs->close(files[fd].mnt, files[fd].fpriv);
    files[fd].used = false;
    return r;
}

int vfs_read(int fd, void *buf, uint32_t len)
{
    if (fd < 0 || fd >= VFS_MAX_FILES || !files[fd].used) return VFS_ERR_BADFD;
    uint32_t actual = 0;
    int r = files[fd].mnt->fs->read(files[fd].mnt, files[fd].fpriv, buf, len, &actual);
    if (r != VFS_OK) return r;
    return (int)actual;
}

int vfs_write(int fd, const void *buf, uint32_t len)
{
    if (fd < 0 || fd >= VFS_MAX_FILES || !files[fd].used) return VFS_ERR_BADFD;
    uint32_t actual = 0;
    int r = files[fd].mnt->fs->write(files[fd].mnt, files[fd].fpriv, buf, len, &actual);
    if (r != VFS_OK) return r;
    return (int)actual;
}

int vfs_ftruncate(int fd, uint32_t size)
{
    if (fd < 0 || fd >= VFS_MAX_FILES || !files[fd].used) return VFS_ERR_BADFD;
    if (!files[fd].mnt->fs->ftruncate) return VFS_ERR_INVAL;
    return files[fd].mnt->fs->ftruncate(files[fd].mnt, files[fd].fpriv, size);
}

int vfs_seek(int fd, int32_t offset, int whence)
{
    if (fd < 0 || fd >= VFS_MAX_FILES || !files[fd].used) return VFS_ERR_BADFD;
    uint32_t newpos = 0;
    if (!files[fd].mnt->fs->seek) return VFS_ERR_INVAL;          /* driver can't seek */
    int r = files[fd].mnt->fs->seek(files[fd].mnt, files[fd].fpriv, offset, whence, &newpos);
    if (r != VFS_OK) return r;
    files[fd].pos = newpos;
    return (int)newpos;
}

int vfs_stat(const char *path, vfs_stat_t *st)
{
    vfs_mount_t *mnt = find_mount(path);
    if (!mnt) return VFS_ERR_NOMOUNT;
    return mnt->fs->stat(mnt, relative_path(mnt, path), st);
}

int vfs_mount_index(const char *path)
{
    vfs_mount_t *mnt = find_mount(path);
    return mnt ? (int)(mnt - mounts) : -1;
}

int vfs_statfs(const char *path, vfs_statfs_t *st, const char **fsname)
{
    vfs_mount_t *mnt = find_mount(path);
    if (!mnt) return VFS_ERR_NOMOUNT;
    if (fsname) *fsname = mnt->fs->name;
    if (!mnt->fs->statfs) return VFS_ERR_INVAL;
    st->label[0] = '\0';
    return mnt->fs->statfs(mnt, st);
}

int vfs_unlink(const char *path)
{
    vfs_mount_t *mnt = find_mount(path);
    if (!mnt) return VFS_ERR_NOMOUNT;
    return mnt->fs->unlink(mnt, relative_path(mnt, path));
}

int vfs_rename(const char *old, const char *nw)
{
    vfs_mount_t *mnt = find_mount(old);
    if (!mnt) return VFS_ERR_NOMOUNT;
    /* Cross-mount rename not supported */
    vfs_mount_t *mnt2 = find_mount(nw);
    if (mnt != mnt2) return VFS_ERR_INVAL;
    if (!mnt->fs->rename) return VFS_ERR_ROFS;
    return mnt->fs->rename(mnt, relative_path(mnt, old), relative_path(mnt, nw));
}

int vfs_mkdir(const char *path)
{
    vfs_mount_t *mnt = find_mount(path);
    if (!mnt) return VFS_ERR_NOMOUNT;
    return mnt->fs->mkdir(mnt, relative_path(mnt, path));
}

/* Directory operations */

int vfs_opendir(const char *path)
{
    vfs_mount_t *mnt = find_mount(path);
    if (!mnt) return VFS_ERR_NOMOUNT;

    int di = alloc_dfd();
    if (di < 0) return di;

    void *dpriv = NULL;
    int r = mnt->fs->opendir(mnt, relative_path(mnt, path), &dpriv);
    if (r != VFS_OK) return r;

    dirs[di].used  = true;
    dirs[di].mnt   = mnt;
    dirs[di].dpriv = dpriv;

    /* Return as offset to distinguish from file fds */
    return di + VFS_MAX_FILES;
}

int vfs_readdir(int dfd, vfs_dirent_t *ent)
{
    int di = dfd - VFS_MAX_FILES;
    if (di < 0 || di >= VFS_MAX_DIRS || !dirs[di].used) return VFS_ERR_BADFD;
    return dirs[di].mnt->fs->readdir(dirs[di].mnt, dirs[di].dpriv, ent);
}

int vfs_closedir(int dfd)
{
    int di = dfd - VFS_MAX_FILES;
    if (di < 0 || di >= VFS_MAX_DIRS || !dirs[di].used) return VFS_ERR_BADFD;
    int r = dirs[di].mnt->fs->closedir(dirs[di].mnt, dirs[di].dpriv);
    dirs[di].used = false;
    return r;
}
void vfs_unix_to_dos(unsigned long long t, uint16_t *date, uint16_t *time)
{
    *date = *time = 0;
    unsigned long long days = t / 86400, secs = t % 86400;
    uint32_t y = 1970;
    for (;;) {
        uint32_t yd = (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0)) ? 366 : 365;
        if (days < yd) break;
        days -= yd;
        if (++y > 2107) return;
    }
    if (y < 1980) return;
    static const uint8_t mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    uint32_t mo = 0;
    for (; mo < 11; mo++) {
        uint32_t md = mdays[mo] + (mo == 1 && (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0)));
        if (days < md) break;
        days -= md;
    }
    *date = (uint16_t)(((y - 1980) << 9) | ((mo + 1) << 5) | (days + 1));
    *time = (uint16_t)(((secs / 3600) << 11) | (((secs / 60) % 60) << 5) | ((secs % 60) / 2));
}
