
#ifndef VFS_H
#define VFS_H

#include <types.h>

struct block_device;

#define VFS_MAX_PATH      256
#define VFS_MAX_NAME      64
#define VFS_MAX_OPEN      16
#define VFS_MAX_MOUNTS    4
#define VFS_MAX_FILE_SIZE 524288

#define VFS_TYPE_MASK     0xF000
#define VFS_TYPE_REG      0x1000
#define VFS_TYPE_DIR      0x2000
#define VFS_TYPE_CHR      0x3000
#define VFS_TYPE_BLK      0x4000

/* VFS_TYPE_* is a tagged type field, not a set of independent bit flags. */
#define VFS_IS_TYPE(mode, type) (((mode) & VFS_TYPE_MASK) == (type))
#define VFS_IS_REG(mode)        VFS_IS_TYPE((mode), VFS_TYPE_REG)
#define VFS_IS_DIR(mode)        VFS_IS_TYPE((mode), VFS_TYPE_DIR)
#define VFS_IS_CHR(mode)        VFS_IS_TYPE((mode), VFS_TYPE_CHR)
#define VFS_IS_BLK(mode)        VFS_IS_TYPE((mode), VFS_TYPE_BLK)

#define VFS_PERM_R        0x0100
#define VFS_PERM_W        0x0080
#define VFS_PERM_X        0x0040
#define VFS_PERM_GR       0x0020
#define VFS_PERM_GW       0x0010
#define VFS_PERM_GX       0x0008
#define VFS_PERM_OR       0x0004
#define VFS_PERM_OW       0x0002
#define VFS_PERM_OX       0x0001
#define VFS_PERM_RWX_U    (VFS_PERM_R | VFS_PERM_W | VFS_PERM_X)
#define VFS_PERM_RWX_G    (VFS_PERM_GR | VFS_PERM_GW | VFS_PERM_GX)
#define VFS_PERM_RWX_O    (VFS_PERM_OR | VFS_PERM_OW | VFS_PERM_OX)
#define VFS_PERM_RWX_ALL  (VFS_PERM_RWX_U | VFS_PERM_RWX_G | VFS_PERM_RWX_O)
#define VFS_PERM_DEFAULT  (VFS_PERM_RWX_U | VFS_PERM_GR | VFS_PERM_OR)

#define VFS_SEEK_SET      0
#define VFS_SEEK_CUR      1
#define VFS_SEEK_END      2

#define VFS_OK            0
#define VFS_ERR_IO        (-1)
#define VFS_ERR_NOTFOUND  (-2)
#define VFS_ERR_EXISTS    (-3)
#define VFS_ERR_FULL      (-4)
#define VFS_ERR_NOMEM     (-5)
#define VFS_ERR_INVAL     (-6)
#define VFS_ERR_NOTDIR    (-7)
#define VFS_ERR_ISDIR     (-8)
#define VFS_ERR_PERM      (-9)
#define VFS_ERR_READONLY  (-10)
#define VFS_ERR_BUSY      (-11)
#define VFS_ERR_NOTSUP    (-12)

struct vfs_inode;

struct vfs_file;

struct vfs_mount;

struct vfs_inode_ops {
    int (*read)(struct vfs_inode *inode, void *buf, size_t size, size_t offset);
    int (*write)(struct vfs_inode *inode, const void *buf, size_t size, size_t offset);
    int (*readdir)(struct vfs_inode *inode, size_t entry, char *name, size_t *inode_out);
    int (*find)(struct vfs_inode *inode, const char *name, size_t *inode_out);
};

struct vfs_file_ops {
    int (*read)(struct vfs_file *file, void *buf, size_t size);
    int (*write)(struct vfs_file *file, const void *buf, size_t size);
    int (*seek)(struct vfs_file *file, size_t offset, int whence);
    int (*close)(struct vfs_file *file);
};

struct vfs_fs_ops {
    int (*mount)(struct vfs_mount *mount);
    int (*unmount)(struct vfs_mount *mount);
    int (*root)(struct vfs_mount *mount, struct vfs_inode **inode);
    int (*load_inode)(struct vfs_mount *mount, u32 fs_ino, struct vfs_inode **inode);
    /* Optional persistent namespace operations.  Filesystems which do not
       implement these callbacks remain read-only through the generic VFS. */
    int (*create)(struct vfs_inode *parent, const char *name, u32 mode,
                  struct vfs_inode **created);
    int (*mkdir)(struct vfs_inode *parent, const char *name, u32 mode,
                 struct vfs_inode **created);
    int (*unlink)(struct vfs_inode *parent, const char *name,
                  struct vfs_inode *target);
    int (*truncate)(struct vfs_inode *inode);
};

struct vfs_inode {
    u32 ino;
    u32 mode;
    u32 size;
    u32 uid;          
    u32 gid;          
    u32 parent;     
    u32 atime;
    u32 mtime;
    u32 ctime;
    /*
     * File contents live in a separately allocated buffer.  The old
     * fixed-size 512 KiB array made every filesystem inode ~0x81140 bytes,
     * which caused kmalloc() to allocate half a MiB for every FAT32/ISO9660
     * inode lookup and eventually exhausted/unmapped the kernel heap.
     */
    char *file_data;
    u32 data_capacity;
    struct { char name[64]; u32 inode_num; } entries[64];
    int entry_count;
    void *data;
    struct vfs_mount *mount;
    struct vfs_inode_ops *ops;
};

struct vfs_file {
    char name[VFS_MAX_NAME];
    size_t pos;
    u32 flags;
    struct vfs_inode *inode;
    struct vfs_file_ops *ops;
    void *data;
    bool in_use;
};

struct vfs_mount {
    char path[VFS_MAX_PATH];
    struct vfs_inode *device;
    struct vfs_inode *root;
    struct vfs_fs_ops *fs_ops;
    struct block_device *block_dev;
    void *data;
    bool read_only;
    bool in_use;
};

int vfs_init(void);

int vfs_open(const char *path, u32 flags);
int vfs_close(int fd);
int vfs_read(int fd, void *buf, size_t size);
int vfs_write(int fd, const void *buf, size_t size);
int vfs_seek(int fd, size_t offset, int whence);

int vfs_opendir(const char *path);
int vfs_readdir(int fd, char *name, size_t *ino);
int vfs_closedir(int fd);

int vfs_stat(const char *path, struct vfs_inode *stat);
int vfs_stat_by_ino(u32 ino, struct vfs_inode *stat);
int vfs_mkdir(const char *path);
int vfs_touch(const char *path);
int vfs_unlink(const char *path);

int vfs_mount_fs(const char *device, const char *path, struct vfs_fs_ops *fs_ops);
int vfs_unmount(const char *path);
int vfs_sync_block_devices(void);

/* Pseudo-terminal pipe support (used by the graphical terminal as a pty) */
int vfs_pipe(int fds[2]);
int vfs_dup2(int oldfd, int newfd);

void vfs_resolve_path(const char *path, char *resolved);

int vfs_truncate(int fd);
void vfs_debug_print(int fd);
void vfs_console_init(void);

struct vfs_file* vfs_get_file(int fd);

/* Per-process file descriptor table helpers. */
struct vfs_file* vfs_proc_files(void);          /* current proc's table (auto-alloc) */
int  vfs_proc_files_clone(void *child_proc);    /* child inherits parent's table */
void vfs_proc_files_release(void *proc);        /* close all fds + free table */

bool vfs_check_permission(struct vfs_inode *inode, u32 access_type);
int vfs_chmod(const char *path, u32 mode);
int vfs_chown(const char *path, u32 uid, u32 gid);

struct vfs_file_ops* tty_get_ops(void);
struct vfs_file_ops* serial_get_ops(void);

#endif
