
#ifndef VFS_H
#define VFS_H
#include "../include/types.h"
#define VFS_MAX_PATH      256
#define VFS_MAX_NAME      256
#define VFS_MAX_OPEN      32
#define VFS_MAX_MOUNTS    4

#define VFS_TYPE_MASK     0xF000
#define VFS_TYPE_REG      0x1000
#define VFS_TYPE_DIR      0x2000
#define VFS_TYPE_CHR      0x3000
#define VFS_TYPE_BLK      0x4000

#define VFS_PERM_R        0x0100
#define VFS_PERM_W        0x0080
#define VFS_PERM_X        0x0040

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
};

struct vfs_inode {
    size_t ino;
    size_t size;
    u32 mode;
    u32 uid;
    u32 gid;
    u32 atime;
    u32 mtime;
    u32 ctime;
    char *file_data;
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
    void *data;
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
int vfs_mkdir(const char *path);
int vfs_touch(const char *path);
int vfs_unlink(const char *path);

int vfs_mount_fs(const char *device, const char *path, struct vfs_fs_ops *fs_ops);
int vfs_unmount(const char *path);

struct vfs_file *vfs_get_file(int fd);
struct vfs_mount *vfs_find_mount(const char *path);
void vfs_resolve_path(const char *path, char *resolved);

int vfs_truncate(int fd);
void vfs_debug_print(int fd);

#endif
