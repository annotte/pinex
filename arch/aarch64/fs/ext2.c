
 
#include "ext2.h"
#include "vfs.h"
#include "../include/string.h"
#include "../include/mm.h"
#include "../drivers/video/vga.h"

static struct ext2_block_dev *current_block_dev = NULL;

void ext2_set_block_dev(struct ext2_fs_data *fs, struct ext2_block_dev *dev) {
    current_block_dev = dev;
}

static int ext2_read_block(struct ext2_fs_data *fs, u32 block, void *buffer) {
    if (!current_block_dev || !current_block_dev->read_block) {
        return -1;
    }
    return current_block_dev->read_block(current_block_dev->dev, block, buffer);
}

static u32 ext2_inode_to_group(struct ext2_fs_data *fs, u32 inode) {
    return (inode - 1) / fs->inodes_per_group;
}

static u32 ext2_inode_to_offset(struct ext2_fs_data *fs, u32 inode) {
    return (inode - 1) % fs->inodes_per_group;
}

static int ext2_read_inode(struct ext2_fs_data *fs, u32 inode_num, struct ext2_inode *inode) {
    if (inode_num == 0 || inode_num > fs->super.s_inodes_count) {
        return -1;
    }
    
    u32 group = ext2_inode_to_group(fs, inode_num);
    u32 offset = ext2_inode_to_offset(fs, inode_num);
    

    u32 inode_table_block = fs->bg_desc[group].bg_inode_table;
    u32 inode_block = inode_table_block + (offset * fs->inode_size) / fs->block_size;
    u32 inode_offset = (offset * fs->inode_size) % fs->block_size;
    

    int ret = ext2_read_block(fs, inode_block, fs->block_buffer);
    if (ret < 0) {
        return -1;
    }
    

    kmemcpy(inode, (u8*)fs->block_buffer + inode_offset, sizeof(struct ext2_inode));
    return 0;
}

static u32 ext2_get_block(struct ext2_fs_data *fs, struct ext2_inode *inode, u32 block_idx) {
    u32 blocks_per_ind = fs->block_size / 4;
    u32 blocks_per_dind = blocks_per_ind * blocks_per_ind;
    
    if (block_idx < 12) {

        return inode->i_block[block_idx];
    }
    
    block_idx -= 12;
    
    if (block_idx < blocks_per_ind) {

        if (inode->i_block[12] == 0) return 0;
        
        u32 *indirect = (u32*)fs->block_buffer;
        ext2_read_block(fs, inode->i_block[12], indirect);
        return indirect[block_idx];
    }
    
    block_idx -= blocks_per_ind;
    
    if (block_idx < blocks_per_dind) {
        return 0;
    }
    return 0;
}

static void ext2_inode_to_vfs(struct ext2_inode *ext2_inode, struct vfs_inode *vfs_inode) {
    vfs_inode->mode = 0;
    

    switch (ext2_inode->i_mode & EXT2_S_IFMT) {
        case EXT2_S_IFREG:
            vfs_inode->mode |= VFS_TYPE_REG;
            break;
        case EXT2_S_IFDIR:
            vfs_inode->mode |= VFS_TYPE_DIR;
            break;
        case EXT2_S_IFCHR:
            vfs_inode->mode |= VFS_TYPE_CHR;
            break;
        case EXT2_S_IFBLK:
            vfs_inode->mode |= VFS_TYPE_BLK;
            break;
        default:
            vfs_inode->mode |= VFS_TYPE_REG;
            break;
    }
    

    vfs_inode->mode |= (ext2_inode->i_mode & 0x0FFF);
    
    vfs_inode->size = ext2_inode->i_size;
    vfs_inode->uid = ext2_inode->i_uid;
    vfs_inode->gid = ext2_inode->i_gid;
    vfs_inode->atime = ext2_inode->i_atime;
    vfs_inode->mtime = ext2_inode->i_mtime;
    vfs_inode->ctime = ext2_inode->i_ctime;
}

static int ext2_file_read(struct vfs_inode *inode, void *buf, size_t size, size_t offset) {
    struct ext2_inode_data *ext2_data = (struct ext2_inode_data*)inode->data;
    struct ext2_fs_data *fs = (struct ext2_fs_data*)inode->mount->data;
    
    if (offset >= inode->size) {
        return 0;
    }
    
    size_t to_read = size;
    if (offset + to_read > inode->size) {
        to_read = inode->size - offset;
    }
    
    u32 start_block = offset / fs->block_size;
    u32 end_block = (offset + to_read + fs->block_size - 1) / fs->block_size;
    u32 blocks_needed = end_block - start_block;
    
    u8 *buffer = (u8*)buf;
    size_t bytes_read = 0;
    
    for (u32 i = 0; i < blocks_needed; i++) {
        u32 block_num = ext2_get_block(fs, &ext2_data->inode, start_block + i);
        if (block_num == 0) {
            size_t block_offset = (i == 0) ? (offset % fs->block_size) : 0;
            size_t block_size = (i == blocks_needed - 1) ?
                ((offset + to_read) % fs->block_size) : fs->block_size;
            if (block_size == 0) block_size = fs->block_size;
            kmemset(buffer + bytes_read, 0, block_size - block_offset);
            bytes_read += block_size - block_offset;
        } else {
            ext2_read_block(fs, block_num, fs->block_buffer);

            size_t block_offset = (i == 0) ? (offset % fs->block_size) : 0;
            size_t block_size = (i == blocks_needed - 1) ?
                ((offset + to_read) % fs->block_size) : fs->block_size;
            if (block_size == 0) block_size = fs->block_size;

            size_t copy_size = block_size - block_offset;
            kmemcpy(buffer + bytes_read, (u8*)fs->block_buffer + block_offset, copy_size);
            bytes_read += copy_size;
        }
    }
    
    return bytes_read;
}

static int ext2_dir_readdir(struct vfs_inode *inode, size_t entry, char *name, size_t *inode_out) {
    struct ext2_inode_data *ext2_data = (struct ext2_inode_data*)inode->data;
    struct ext2_fs_data *fs = (struct ext2_fs_data*)inode->mount->data;
    
    if (!(inode->mode & VFS_TYPE_DIR)) {
        return VFS_ERR_NOTDIR;
    }
    
    size_t offset = 0;
    size_t current_entry = 0;
    
    while (offset < inode->size) {
        u32 block_num = ext2_get_block(fs, &ext2_data->inode, offset / fs->block_size);
        if (block_num == 0) {
            break;
        }
        
        ext2_read_block(fs, block_num, fs->block_buffer);
        
        size_t block_offset = offset % fs->block_size;
        
        while (block_offset < fs->block_size) {
            struct ext2_dir_entry *dir = (struct ext2_dir_entry*)((u8*)fs->block_buffer + block_offset);
            
            if (dir->rec_len == 0) {
                break;
            }
            
            if (dir->inode != 0 && current_entry == entry) {

                kmemcpy(name, dir->name, dir->name_len);
                name[dir->name_len] = '\0';
                *inode_out = dir->inode;
                return VFS_OK;
            }
            
            if (dir->inode != 0) {
                current_entry++;
            }
            
            block_offset += dir->rec_len;
        }
        
        offset += fs->block_size;
    }
    
    return VFS_ERR_NOTFOUND;
}

static int ext2_dir_find(struct vfs_inode *inode, const char *name, size_t *inode_out) {
    struct ext2_inode_data *ext2_data = (struct ext2_inode_data*)inode->data;
    struct ext2_fs_data *fs = (struct ext2_fs_data*)inode->mount->data;

    if (!(inode->mode & VFS_TYPE_DIR)) {
        return VFS_ERR_NOTDIR;
    }

    size_t name_len = kstrlen(name);
    size_t offset = 0;

    while (offset < inode->size) {
        u32 block_num = ext2_get_block(fs, &ext2_data->inode, offset / fs->block_size);
        if (block_num == 0) {
            break;
        }

        ext2_read_block(fs, block_num, fs->block_buffer);

        size_t block_offset = offset % fs->block_size;

        while (block_offset < fs->block_size) {
            struct ext2_dir_entry *dir = (struct ext2_dir_entry*)((u8*)fs->block_buffer + block_offset);

            if (dir->rec_len == 0) {
                break;
            }

            if (dir->inode != 0 && dir->name_len == name_len &&
                kstrncmp(dir->name, name, name_len) == 0) {
                *inode_out = dir->inode;
                return VFS_OK;
            }

            block_offset += dir->rec_len;
        }
        
        offset += fs->block_size;
    }
    
    return VFS_ERR_NOTFOUND;
}

static struct vfs_inode_ops ext2_dir_ops = {
    .read = NULL,
    .write = NULL,
    .readdir = ext2_dir_readdir,
    .find = ext2_dir_find,
};

static struct vfs_inode_ops ext2_file_ops = {
    .read = ext2_file_read,
    .write = NULL,
    .readdir = NULL,
    .find = NULL,
};

int ext2_mount(struct vfs_mount *mount) {
    vga_putln("[ext2] Mounting filesystem...", ATTR_INFO);

    
    struct ext2_fs_data *fs = (struct ext2_fs_data*)kmalloc(sizeof(struct ext2_fs_data));
    if (!fs) {
        vga_putln("[ext2] Failed to allocate filesystem data", ATTR_ERROR);
        return VFS_ERR_NOMEM;
    }
    kmemset(fs, 0, sizeof(struct ext2_fs_data));

    fs->block_buffer = kmalloc(4096);
    if (!fs->block_buffer) {
        vga_putln("[ext2] Failed to allocate block buffer", ATTR_ERROR);
        return VFS_ERR_NOMEM;
    }

    ext2_read_block(fs, EXT2_SUPERBLOCK_OFFSET / 1024, fs->block_buffer);
    kmemcpy(&fs->super, (u8*)fs->block_buffer + EXT2_SUPERBLOCK_OFFSET % 4096, sizeof(struct ext2_superblock));
    

    if (fs->super.s_magic != EXT2_SUPER_MAGIC) {
        vga_putln("[ext2] Invalid superblock magic", ATTR_ERROR);
        return VFS_ERR_IO;
    }
    
    vga_putln("[ext2] Superblock OK", ATTR_OK);
    vga_putln("[ext2] Volume: ", ATTR_INFO);
    vga_putln(fs->super.s_volume_name, ATTR_INFO);
    

    fs->block_size = 1024 << fs->super.s_log_block_size;
    fs->blocks_per_group = fs->super.s_blocks_per_group;
    fs->inodes_per_group = fs->super.s_inodes_per_group;
    fs->inode_size = fs->super.s_inode_size;
    if (fs->inode_size == 0) fs->inode_size = EXT2_INODE_SIZE;
    fs->desc_per_block = fs->block_size / sizeof(struct ext2_block_group);
    fs->total_groups = (fs->super.s_blocks_count + fs->blocks_per_group - 1) / fs->blocks_per_group;
    
    vga_putln("[ext2] Block size: ", ATTR_INFO);
    

    u32 bgd_start = (EXT2_SUPERBLOCK_OFFSET + sizeof(struct ext2_superblock) + fs->block_size - 1) / fs->block_size;
    u32 bgd_blocks = (fs->total_groups * sizeof(struct ext2_block_group) + fs->block_size - 1) / fs->block_size;
    
    fs->bg_desc = (struct ext2_block_group*)kmalloc(bgd_blocks * fs->block_size);
    if (!fs->bg_desc) {
        return VFS_ERR_NOMEM;
    }
    
    for (u32 i = 0; i < bgd_blocks; i++) {
        ext2_read_block(fs, bgd_start + i, (u8*)fs->bg_desc + i * fs->block_size);
    }
    
    vga_putln("[ext2] Block group descriptors loaded", ATTR_OK);
    
    mount->data = fs;
    return VFS_OK;
}

int ext2_unmount(struct vfs_mount *mount) {
    struct ext2_fs_data *fs = (struct ext2_fs_data*)mount->data;
    
    if (fs) {
        if (fs->bg_desc) {
            kfree(fs->bg_desc);
        }
        if (fs->block_buffer) {
            kfree(fs->block_buffer);
        }
        kfree(fs);
    }
    
    return VFS_OK;
}

int ext2_root(struct vfs_mount *mount, struct vfs_inode **inode) {
    struct ext2_fs_data *fs = (struct ext2_fs_data*)mount->data;
    
    *inode = (struct vfs_inode*)kmalloc(sizeof(struct vfs_inode));
    if (!*inode) {
        return VFS_ERR_NOMEM;
    }

    struct ext2_inode_data *ext2_data = (struct ext2_inode_data*)kmalloc(sizeof(struct ext2_inode_data));
    if (!ext2_data) {
        kfree(*inode);
        return VFS_ERR_NOMEM;
    }
    
    ext2_read_inode(fs, 2, &ext2_data->inode);
    ext2_data->inode_num = 2;
    
    ext2_inode_to_vfs(&ext2_data->inode, *inode);
    (*inode)->data = ext2_data;
    (*inode)->mount = mount;
    
    if ((*inode)->mode & VFS_TYPE_DIR) {
        (*inode)->ops = &ext2_dir_ops;
    } else {
        (*inode)->ops = &ext2_file_ops;
    }
    
    vga_putln("[ext2] Root inode loaded", ATTR_OK);
    
    return VFS_OK;
}

struct vfs_fs_ops ext2_fs_ops = {
    .mount = ext2_mount,
    .unmount = ext2_unmount,
    .root = ext2_root,
};
