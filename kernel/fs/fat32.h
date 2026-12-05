
#ifndef FAT32_H
#define FAT32_H

#include "vfs.h"
#include "block.h"

extern struct vfs_fs_ops fat32_fs_ops;

int fat32_mount(struct vfs_mount *mount);
int fat32_unmount(struct vfs_mount *mount);
int fat32_root(struct vfs_mount *mount, struct vfs_inode **inode);
int fat32_load_inode(struct vfs_mount *mount, u32 ino, struct vfs_inode **inode);

#endif
