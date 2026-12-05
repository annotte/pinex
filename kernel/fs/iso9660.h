
#ifndef ISO9660_H
#define ISO9660_H

#include "vfs.h"
#include "block.h"

extern struct vfs_fs_ops iso9660_fs_ops;

int iso9660_mount(struct vfs_mount *mount);
int iso9660_unmount(struct vfs_mount *mount);
int iso9660_root(struct vfs_mount *mount, struct vfs_inode **inode);
int iso9660_load_inode(struct vfs_mount *mount, u32 ino, struct vfs_inode **inode);

#endif
