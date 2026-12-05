
#include "ext2.h"
#include "vfs.h"
#include <string.h>
#include <mm.h>
#include <vga.h>
#include <rtc.h>

static u32 ext2_inode_to_group(struct ext2_fs_data *fs, u32 inode);
static u32 ext2_inode_to_offset(struct ext2_fs_data *fs, u32 inode);

static int ext2_read_block(struct ext2_fs_data *fs, u32 block, void *buffer) {
    if (!fs || !fs->bdev || !buffer || fs->block_size < 512 ||
        !fs->bdev->sector_size || (fs->block_size % fs->bdev->sector_size) != 0 ||
        block >= fs->super.s_blocks_count)
        return -1;
    u32 sectors = fs->block_size / fs->bdev->sector_size;
    u64 lba = (u64)block * sectors;
    if (lba + sectors > fs->bdev->sector_count) return -1;
    return block_read(fs->bdev, lba, sectors, buffer) == 0 ? 0 : -1;
}

static int ext2_write_block(struct ext2_fs_data *fs, u32 block, const void *buffer) {
    if (!fs || !fs->bdev || !buffer || !fs->writable ||
        fs->block_size < 512 || !fs->bdev->sector_size ||
        (fs->block_size % fs->bdev->sector_size) != 0 ||
        block >= fs->super.s_blocks_count)
        return VFS_ERR_IO;
    u32 sectors = fs->block_size / fs->bdev->sector_size;
    u64 lba = (u64)block * sectors;
    if (lba + sectors > fs->bdev->sector_count) return VFS_ERR_IO;
    return block_write(fs->bdev, lba, sectors, buffer) == 0 ? VFS_OK : VFS_ERR_IO;
}

static u32 ext2_now(void) {
    rtc_time_t t;
    rtc_read(&t);
    if (t.year >= 1970) return (u32)rtc_time_to_epoch(&t);
    return 1;
}

static u32 ext2_group_first_block(struct ext2_fs_data *fs, u32 group) {
    if (fs->pinex_legacy_layout) return group * fs->blocks_per_group;
    return fs->super.s_first_data_block + group * fs->blocks_per_group;
}

static int ext2_write_super(struct ext2_fs_data *fs) {
    if (!fs || !fs->writable || fs->bdev->sector_size != 512) return VFS_ERR_IO;
    fs->super.s_wtime = ext2_now();
    for (u32 g = 0; g < (fs->pinex_legacy_layout ? 1u : fs->total_groups); ++g) {
        u32 block = fs->pinex_legacy_layout ? 1u : ext2_group_first_block(fs, g);
        if (ext2_read_block(fs, block, fs->block_buffer) < 0) return VFS_ERR_IO;
        struct ext2_superblock copy = fs->super;
        copy.s_block_group_nr = (u16)g;
        kmemcpy(fs->block_buffer, &copy, sizeof(copy));
        if (ext2_write_block(fs, block, fs->block_buffer) != VFS_OK) return VFS_ERR_IO;
    }
    return VFS_OK;
}

static int ext2_write_group_descriptors(struct ext2_fs_data *fs) {
    if (!fs || !fs->writable) return VFS_ERR_IO;
    for (u32 i = 0; i < fs->bgd_blocks; ++i) {
        const u8 *src = (const u8*)fs->bg_desc + (usize)i * fs->block_size;
        if (ext2_write_block(fs, fs->bgd_start + i, src) != VFS_OK) return VFS_ERR_IO;
        if (!fs->pinex_legacy_layout) {
            for (u32 g = 1; g < fs->total_groups; ++g) {
                u32 backup = ext2_group_first_block(fs, g) + 1u + i;
                if (ext2_write_block(fs, backup, src) != VFS_OK) return VFS_ERR_IO;
            }
        }
    }
    return VFS_OK;
}

static int ext2_commit_counters(struct ext2_fs_data *fs) {
    if (ext2_write_group_descriptors(fs) != VFS_OK) return VFS_ERR_IO;
    return ext2_write_super(fs);
}

static int ext2_write_inode(struct ext2_fs_data *fs, u32 inode_num,
                            const struct ext2_inode *inode) {
    if (!fs || !inode || !fs->writable || inode_num == 0 ||
        inode_num > fs->super.s_inodes_count || fs->inode_size < sizeof(*inode))
        return VFS_ERR_INVAL;
    u32 group = ext2_inode_to_group(fs, inode_num);
    if (group >= fs->total_groups) return VFS_ERR_INVAL;
    u32 index = ext2_inode_to_offset(fs, inode_num);
    u64 byte_off = (u64)index * fs->inode_size;
    u32 table = fs->bg_desc[group].bg_inode_table;
    u32 block = table + (u32)(byte_off / fs->block_size);
    u32 off = (u32)(byte_off % fs->block_size);
    u32 copied = 0;
    while (copied < sizeof(*inode)) {
        if (ext2_read_block(fs, block, fs->block_buffer) < 0) return VFS_ERR_IO;
        u32 take = fs->block_size - off;
        if (take > sizeof(*inode) - copied) take = (u32)sizeof(*inode) - copied;
        kmemcpy((u8*)fs->block_buffer + off, (const u8*)inode + copied, take);
        if (ext2_write_block(fs, block, fs->block_buffer) != VFS_OK) return VFS_ERR_IO;
        copied += take;
        block++;
        off = 0;
    }
    return VFS_OK;
}

static int ext2_bitmap_change(struct ext2_fs_data *fs, u32 bitmap_block,
                              u32 bit, bool inode_bitmap, bool allocate,
                              u32 group) {
    if (!fs || group >= fs->total_groups || bit >= fs->bitmap_bits)
        return VFS_ERR_FULL;
    if (ext2_read_block(fs, bitmap_block, fs->block_buffer) < 0)
        return VFS_ERR_IO;

    u8 *map = (u8*)fs->block_buffer;
    u32 byte = bit >> 3;
    u8 old_byte = map[byte];
    u8 mask = (u8)(1u << (bit & 7));
    bool was_set = (old_byte & mask) != 0;
    if (allocate == was_set) return allocate ? VFS_ERR_EXISTS : VFS_ERR_INVAL;

    struct ext2_block_group *gd = &fs->bg_desc[group];
    u16 old_group_count = inode_bitmap ? gd->bg_free_inodes_count : gd->bg_free_blocks_count;
    u32 old_super_count = inode_bitmap ? fs->super.s_free_inodes_count : fs->super.s_free_blocks_count;
    if (allocate && (!old_group_count || !old_super_count)) return VFS_ERR_FULL;

    map[byte] = allocate ? (u8)(old_byte | mask) : (u8)(old_byte & (u8)~mask);
    if (ext2_write_block(fs, bitmap_block, map) != VFS_OK) return VFS_ERR_IO;

    if (inode_bitmap) {
        gd->bg_free_inodes_count = allocate ? (u16)(old_group_count - 1) : (u16)(old_group_count + 1);
        fs->super.s_free_inodes_count = allocate ? old_super_count - 1 : old_super_count + 1;
    } else {
        gd->bg_free_blocks_count = allocate ? (u16)(old_group_count - 1) : (u16)(old_group_count + 1);
        fs->super.s_free_blocks_count = allocate ? old_super_count - 1 : old_super_count + 1;
    }

    int rc = ext2_commit_counters(fs);
    if (rc == VFS_OK) return VFS_OK;

    /* Restore RAM counters and the bitmap if any metadata write failed. */
    if (inode_bitmap) {
        gd->bg_free_inodes_count = old_group_count;
        fs->super.s_free_inodes_count = old_super_count;
    } else {
        gd->bg_free_blocks_count = old_group_count;
        fs->super.s_free_blocks_count = old_super_count;
    }
    if (ext2_read_block(fs, bitmap_block, fs->block_buffer) == 0) {
        map = (u8*)fs->block_buffer;
        map[byte] = old_byte;
        (void)ext2_write_block(fs, bitmap_block, map);
    }
    (void)ext2_commit_counters(fs);
    return VFS_ERR_IO;
}

static int ext2_alloc_block(struct ext2_fs_data *fs, u32 *block_out) {
    if (!fs || !block_out || !fs->writable) return VFS_ERR_READONLY;
    for (u32 g = 0; g < fs->total_groups; ++g) {
        struct ext2_block_group *gd = &fs->bg_desc[g];
        if (!gd->bg_free_blocks_count) continue;
        if (ext2_read_block(fs, gd->bg_block_bitmap, fs->block_buffer) < 0) return VFS_ERR_IO;
        u8 *map = (u8*)fs->block_buffer;
        u64 base = ext2_group_first_block(fs, g);
        if (base >= fs->super.s_blocks_count) continue;
        u64 span = fs->blocks_per_group;
        if (span > fs->super.s_blocks_count - base) span = fs->super.s_blocks_count - base;
        if (span > fs->bitmap_bits) span = fs->bitmap_bits;
        for (u32 bit = 0; bit < (u32)span; ++bit) {
            u64 block64 = base + bit;
            if (block64 < fs->super.s_first_data_block) continue;
            u8 mask = (u8)(1u << (bit & 7));
            if (map[bit >> 3] & mask) continue;
            int rc = ext2_bitmap_change(fs, gd->bg_block_bitmap, bit, false, true, g);
            if (rc != VFS_OK) return rc;
            *block_out = (u32)block64;
            kmemset(fs->block_buffer, 0, fs->block_size);
            if (ext2_write_block(fs, *block_out, fs->block_buffer) != VFS_OK) {
                (void)ext2_bitmap_change(fs, gd->bg_block_bitmap, bit, false, false, g);
                return VFS_ERR_IO;
            }
            return VFS_OK;
        }
    }
    return VFS_ERR_FULL;
}

static int ext2_free_block(struct ext2_fs_data *fs, u32 block) {
    if (!fs || !fs->writable || block < fs->super.s_first_data_block ||
        block >= fs->super.s_blocks_count) return VFS_ERR_INVAL;
    u32 group, bit;
    if (fs->pinex_legacy_layout) {
        group = block / fs->blocks_per_group;
        bit = block % fs->blocks_per_group;
    } else {
        u32 rel = block - fs->super.s_first_data_block;
        group = rel / fs->blocks_per_group;
        bit = rel % fs->blocks_per_group;
    }
    if (group >= fs->total_groups || bit >= fs->bitmap_bits) return VFS_ERR_INVAL;
    return ext2_bitmap_change(fs, fs->bg_desc[group].bg_block_bitmap,
                              bit, false, false, group);
}

static int ext2_alloc_inode(struct ext2_fs_data *fs, bool is_dir, u32 *ino_out) {
    if (!fs || !ino_out || !fs->writable) return VFS_ERR_READONLY;
    for (u32 g = 0; g < fs->total_groups; ++g) {
        struct ext2_block_group *gd = &fs->bg_desc[g];
        if (!gd->bg_free_inodes_count) continue;
        if (ext2_read_block(fs, gd->bg_inode_bitmap, fs->block_buffer) < 0) return VFS_ERR_IO;
        u8 *map = (u8*)fs->block_buffer;
        u64 base = (u64)g * fs->inodes_per_group;
        u64 span = fs->inodes_per_group;
        if (span > fs->super.s_inodes_count - (base < fs->super.s_inodes_count ? base : fs->super.s_inodes_count))
            span = fs->super.s_inodes_count - base;
        if (span > fs->bitmap_bits) span = fs->bitmap_bits;
        for (u32 bit = 0; bit < (u32)span; ++bit) {
            u64 ino64 = base + bit + 1;
            if (ino64 < (fs->super.s_first_ino ? fs->super.s_first_ino : 11) ||
                ino64 > fs->super.s_inodes_count) continue;
            u8 mask = (u8)(1u << (bit & 7));
            if (map[bit >> 3] & mask) continue;
            int rc = ext2_bitmap_change(fs, gd->bg_inode_bitmap, bit, true, true, g);
            if (rc != VFS_OK) return rc;
            if (is_dir) {
                u16 old_dirs = gd->bg_used_dirs_count;
                gd->bg_used_dirs_count++;
                rc = ext2_commit_counters(fs);
                if (rc != VFS_OK) {
                    gd->bg_used_dirs_count = old_dirs;
                    (void)ext2_commit_counters(fs);
                    (void)ext2_bitmap_change(fs, gd->bg_inode_bitmap, bit, true, false, g);
                    return rc;
                }
            }
            *ino_out = (u32)ino64;
            return VFS_OK;
        }
    }
    return VFS_ERR_FULL;
}

static int ext2_free_inode(struct ext2_fs_data *fs, u32 ino, bool is_dir) {
    if (!fs || !fs->writable || ino == 0 || ino > fs->super.s_inodes_count) return VFS_ERR_INVAL;
    u32 idx = ino - 1;
    u32 group = idx / fs->inodes_per_group;
    u32 bit = idx % fs->inodes_per_group;
    if (group >= fs->total_groups || bit >= fs->bitmap_bits) return VFS_ERR_INVAL;
    int rc = ext2_bitmap_change(fs, fs->bg_desc[group].bg_inode_bitmap,
                                bit, true, false, group);
    if (rc == VFS_OK && is_dir && fs->bg_desc[group].bg_used_dirs_count)
        fs->bg_desc[group].bg_used_dirs_count--;
    if (rc == VFS_OK) rc = ext2_commit_counters(fs);
    return rc;
}

static u32 ext2_max_file_size(struct ext2_fs_data *fs) {
    u64 blocks = 12ULL + fs->block_size / sizeof(u32);
    u64 max = blocks * fs->block_size;
    if (max > VFS_MAX_FILE_SIZE) max = VFS_MAX_FILE_SIZE;
    return (u32)max;
}

static int ext2_ensure_data_block(struct ext2_fs_data *fs, struct ext2_inode *inode,
                                  u32 index, u32 *block_out) {
    u32 sectors_accounted = fs->block_size / 512;
    if (index < 12) {
        if (!inode->i_block[index]) {
            u32 b;
            int rc = ext2_alloc_block(fs, &b);
            if (rc != VFS_OK) return rc;
            inode->i_block[index] = b;
            inode->i_blocks += sectors_accounted;
        }
        *block_out = inode->i_block[index];
        return VFS_OK;
    }
    index -= 12;
    u32 per = fs->block_size / sizeof(u32);
    if (index >= per) return VFS_ERR_FULL; /* double-indirect writes are not enabled */
    if (!inode->i_block[12]) {
        u32 b;
        int rc = ext2_alloc_block(fs, &b);
        if (rc != VFS_OK) return rc;
        inode->i_block[12] = b;
        inode->i_blocks += sectors_accounted;
    }
    if (ext2_read_block(fs, inode->i_block[12], fs->block_buffer) < 0) return VFS_ERR_IO;
    u32 *entries = (u32*)fs->block_buffer;
    if (!entries[index]) {
        u32 b;
        int rc = ext2_alloc_block(fs, &b);
        if (rc != VFS_OK) return rc;
        if (ext2_read_block(fs, inode->i_block[12], fs->block_buffer) < 0) {
            (void)ext2_free_block(fs, b);
            return VFS_ERR_IO;
        }
        entries = (u32*)fs->block_buffer;
        entries[index] = b;
        if (ext2_write_block(fs, inode->i_block[12], entries) != VFS_OK) {
            (void)ext2_free_block(fs, b);
            return VFS_ERR_IO;
        }
        inode->i_blocks += sectors_accounted;
    }
    *block_out = entries[index];
    return VFS_OK;
}

void ext2_set_block_dev(struct ext2_fs_data *fs, struct block_device *dev) {
    if (fs) fs->bdev = dev;
}

static u32 ext2_inode_to_group(struct ext2_fs_data *fs, u32 inode) {
    return (inode - 1) / fs->inodes_per_group;
}
static u32 ext2_inode_to_offset(struct ext2_fs_data *fs, u32 inode) {
    return (inode - 1) % fs->inodes_per_group;
}

static int ext2_read_inode(struct ext2_fs_data *fs, u32 inode_num, struct ext2_inode *inode) {
    if (!fs || !inode || inode_num == 0 || inode_num > fs->super.s_inodes_count) return -1;
    u32 group = ext2_inode_to_group(fs, inode_num);
    if (group >= fs->total_groups) return -1;
    u32 offset = ext2_inode_to_offset(fs, inode_num);
    u32 table = fs->bg_desc[group].bg_inode_table;
    u64 byte_off = (u64)offset * fs->inode_size;
    u32 inode_block = table + (u32)(byte_off / fs->block_size);
    u32 inode_off = (u32)(byte_off % fs->block_size);
    if (ext2_read_block(fs, inode_block, fs->block_buffer) < 0) return -1;
    kmemset(inode, 0, sizeof(*inode));
    u32 copy = fs->inode_size < sizeof(*inode) ? fs->inode_size : sizeof(*inode);
    kmemcpy(inode, (u8*)fs->block_buffer + inode_off, copy);
    return 0;
}

static u32 ext2_get_block(struct ext2_fs_data *fs, struct ext2_inode *inode, u32 block_idx) {
    u32 per = fs->block_size / 4;
    if (block_idx < 12) return inode->i_block[block_idx];
    block_idx -= 12;
    if (block_idx < per) {
        if (!inode->i_block[12]) return 0;
        if (ext2_read_block(fs, inode->i_block[12], fs->block_buffer) < 0) return 0;
        return ((u32*)fs->block_buffer)[block_idx];
    }
    block_idx -= per;
    u32 per2 = per * per;
    if (block_idx < per2) {
        if (!inode->i_block[13]) return 0;
        u32 first = block_idx / per;
        u32 second = block_idx % per;
        if (ext2_read_block(fs, inode->i_block[13], fs->block_buffer) < 0) return 0;
        u32 l1 = ((u32*)fs->block_buffer)[first];
        if (!l1) return 0;
        if (ext2_read_block(fs, l1, fs->block_buffer) < 0) return 0;
        return ((u32*)fs->block_buffer)[second];
    }
    return 0;
}

static void ext2_inode_to_vfs(const struct ext2_inode *e, struct vfs_inode *v) {
    v->mode = 0;
    switch (e->i_mode & EXT2_S_IFMT) {
        case EXT2_S_IFDIR: v->mode |= VFS_TYPE_DIR; break;
        case EXT2_S_IFCHR: v->mode |= VFS_TYPE_CHR; break;
        case EXT2_S_IFBLK: v->mode |= VFS_TYPE_BLK; break;
        default: v->mode |= VFS_TYPE_REG; break;
    }
    v->mode |= (e->i_mode & 0x0FFF);
    v->size = e->i_size;
    v->uid = e->i_uid;
    v->gid = e->i_gid;
    v->atime = e->i_atime;
    v->mtime = e->i_mtime;
    v->ctime = e->i_ctime;
}


static struct vfs_inode_ops ext2_dir_ops;
static int ext2_dir_find(struct vfs_inode *inode, const char *name, size_t *inode_out);
static int ext2_load_inode(struct vfs_mount *mount, u32 inode_num, struct vfs_inode **out);

static int ext2_file_write(struct vfs_inode *inode, const void *buf,
                           size_t size, size_t offset) {
    struct ext2_inode_data *ed = inode ? (struct ext2_inode_data*)inode->data : NULL;
    struct ext2_fs_data *fs = (inode && inode->mount) ?
        (struct ext2_fs_data*)inode->mount->data : NULL;
    if (!ed || !fs || !fs->writable) return VFS_ERR_READONLY;
    if (!VFS_IS_REG(inode->mode)) return VFS_ERR_ISDIR;
    if (!buf && size) return VFS_ERR_INVAL;
    if (offset > ext2_max_file_size(fs) || size > ext2_max_file_size(fs) - offset)
        return VFS_ERR_FULL;
    if (!size) return 0;

    const u8 *src = (const u8*)buf;
    size_t done = 0;
    while (done < size) {
        u32 index = (u32)((offset + done) / fs->block_size);
        u32 within = (u32)((offset + done) % fs->block_size);
        u32 block;
        int rc = ext2_ensure_data_block(fs, &ed->inode, index, &block);
        if (rc != VFS_OK) return done ? (int)done : rc;
        if (ext2_read_block(fs, block, fs->block_buffer) < 0)
            return done ? (int)done : VFS_ERR_IO;
        size_t take = fs->block_size - within;
        if (take > size - done) take = size - done;
        kmemcpy((u8*)fs->block_buffer + within, src + done, take);
        if (ext2_write_block(fs, block, fs->block_buffer) != VFS_OK)
            return done ? (int)done : VFS_ERR_IO;
        done += take;
    }

    u64 end = (u64)offset + done;
    if (end > ed->inode.i_size) ed->inode.i_size = (u32)end;
    ed->inode.i_mtime = ed->inode.i_ctime = ext2_now();
    if (ext2_write_inode(fs, ed->inode_num, &ed->inode) != VFS_OK)
        return done ? (int)done : VFS_ERR_IO;
    inode->size = ed->inode.i_size;
    inode->mtime = ed->inode.i_mtime;
    inode->ctime = ed->inode.i_ctime;
    return (int)done;
}

static u32 ext2_align4(u32 n) { return (n + 3u) & ~3u; }
static u32 ext2_dir_header_size(struct ext2_fs_data *fs) {
    return (fs && fs->pinex_legacy_layout) ? 10u : 8u;
}
static u32 ext2_dir_inode(const u8 *entry) {
    u32 value; kmemcpy(&value, entry, sizeof(value)); return value;
}
static void ext2_dir_set_inode(u8 *entry, u32 value) {
    kmemcpy(entry, &value, sizeof(value));
}
static u32 ext2_dir_rec_len(struct ext2_fs_data *fs, const u8 *entry) {
    if (fs->pinex_legacy_layout) {
        u32 value; kmemcpy(&value, entry + 4, sizeof(value)); return value;
    }
    u16 value; kmemcpy(&value, entry + 4, sizeof(value)); return value;
}
static void ext2_dir_set_rec_len(struct ext2_fs_data *fs, u8 *entry, u32 value) {
    if (fs->pinex_legacy_layout) kmemcpy(entry + 4, &value, sizeof(value));
    else { u16 v = (u16)value; kmemcpy(entry + 4, &v, sizeof(v)); }
}
static u32 ext2_dir_name_len(struct ext2_fs_data *fs, const u8 *entry) {
    return entry[fs->pinex_legacy_layout ? 8 : 6];
}
static void ext2_dir_set_name_len(struct ext2_fs_data *fs, u8 *entry, u32 value) {
    entry[fs->pinex_legacy_layout ? 8 : 6] = (u8)value;
}
static void ext2_dir_set_file_type(struct ext2_fs_data *fs, u8 *entry, u8 value) {
    entry[fs->pinex_legacy_layout ? 9 : 7] = value;
}
static char *ext2_dir_name(struct ext2_fs_data *fs, u8 *entry) {
    return (char*)entry + ext2_dir_header_size(fs);
}
static void ext2_dir_init(struct ext2_fs_data *fs, u8 *entry, u32 ino,
                          u32 rec_len, const char *name, u32 name_len, u8 file_type) {
    kmemset(entry, 0, rec_len);
    ext2_dir_set_inode(entry, ino);
    ext2_dir_set_rec_len(fs, entry, rec_len);
    ext2_dir_set_name_len(fs, entry, name_len);
    ext2_dir_set_file_type(fs, entry, file_type);
    if (name_len) kmemcpy(ext2_dir_name(fs, entry), name, name_len);
}

static int ext2_dir_add_entry(struct vfs_inode *parent, const char *name,
                              u32 child_ino, u8 file_type) {
    struct ext2_inode_data *ped = parent ? (struct ext2_inode_data*)parent->data : NULL;
    struct ext2_fs_data *fs = (parent && parent->mount) ?
        (struct ext2_fs_data*)parent->mount->data : NULL;
    if (!ped || !fs || !fs->writable || !VFS_IS_DIR(parent->mode)) return VFS_ERR_INVAL;
    u32 name_len = (u32)kstrlen(name);
    u32 header = ext2_dir_header_size(fs);
    if (!name_len || name_len > 255) return VFS_ERR_INVAL;
    u32 need = ext2_align4(header + name_len);
    u32 max_blocks = 12u + fs->block_size / sizeof(u32);

    for (u32 bi = 0; bi < max_blocks && (u64)bi * fs->block_size < ped->inode.i_size; ++bi) {
        u32 bn = ext2_get_block(fs, &ped->inode, bi);
        if (!bn) continue;
        if (ext2_read_block(fs, bn, fs->block_buffer) < 0) return VFS_ERR_IO;
        u32 pos = 0;
        while (pos + header <= fs->block_size) {
            u8 *d = (u8*)fs->block_buffer + pos;
            u32 rec_len = ext2_dir_rec_len(fs, d);
            u32 old_name_len = ext2_dir_name_len(fs, d);
            if (rec_len < header || (rec_len & 3u) || pos + rec_len > fs->block_size ||
                old_name_len > rec_len - header) return VFS_ERR_IO;
            if (ext2_dir_inode(d) == 0 && rec_len >= need) {
                ext2_dir_init(fs, d, child_ino, rec_len, name, name_len, file_type);
                if (ext2_write_block(fs, bn, fs->block_buffer) != VFS_OK) return VFS_ERR_IO;
                goto committed;
            }
            if (ext2_dir_inode(d)) {
                u32 ideal = ext2_align4(header + old_name_len);
                if (rec_len >= ideal && rec_len - ideal >= need) {
                    ext2_dir_set_rec_len(fs, d, ideal);
                    u8 *n = d + ideal;
                    ext2_dir_init(fs, n, child_ino, rec_len - ideal, name, name_len, file_type);
                    if (ext2_write_block(fs, bn, fs->block_buffer) != VFS_OK) return VFS_ERR_IO;
                    goto committed;
                }
            }
            pos += rec_len;
        }
    }

    /* No free slot in existing directory blocks: append one new block. */
    {
        u32 bi = (ped->inode.i_size + fs->block_size - 1) / fs->block_size;
        if (bi >= max_blocks) return VFS_ERR_FULL;
        u32 bn;
        int rc = ext2_ensure_data_block(fs, &ped->inode, bi, &bn);
        if (rc != VFS_OK) return rc;
        ext2_dir_init(fs, (u8*)fs->block_buffer, child_ino, fs->block_size,
                      name, name_len, file_type);
        if (ext2_write_block(fs, bn, fs->block_buffer) != VFS_OK) return VFS_ERR_IO;
        ped->inode.i_size = (bi + 1) * fs->block_size;
    }

committed:
    ped->inode.i_mtime = ped->inode.i_ctime = ext2_now();
    if (ext2_write_inode(fs, ped->inode_num, &ped->inode) != VFS_OK) return VFS_ERR_IO;
    parent->size = ped->inode.i_size;
    parent->mtime = ped->inode.i_mtime;
    parent->ctime = ped->inode.i_ctime;
    return VFS_OK;
}

static int ext2_dir_remove_entry(struct vfs_inode *parent, const char *name) {
    struct ext2_inode_data *ped = parent ? (struct ext2_inode_data*)parent->data : NULL;
    struct ext2_fs_data *fs = (parent && parent->mount) ?
        (struct ext2_fs_data*)parent->mount->data : NULL;
    if (!ped || !fs || !fs->writable) return VFS_ERR_INVAL;
    u32 header = ext2_dir_header_size(fs);
    u32 max_blocks = 12u + fs->block_size / sizeof(u32);
    for (u32 bi = 0; bi < max_blocks && (u64)bi * fs->block_size < ped->inode.i_size; ++bi) {
        u32 bn = ext2_get_block(fs, &ped->inode, bi);
        if (!bn) continue;
        if (ext2_read_block(fs, bn, fs->block_buffer) < 0) return VFS_ERR_IO;
        u32 pos = 0;
        u8 *prev = NULL;
        while (pos + header <= fs->block_size) {
            u8 *d = (u8*)fs->block_buffer + pos;
            u32 rec_len = ext2_dir_rec_len(fs, d);
            u32 name_len = ext2_dir_name_len(fs, d);
            if (rec_len < header || (rec_len & 3u) || pos + rec_len > fs->block_size ||
                name_len > rec_len - header) return VFS_ERR_IO;
            if (ext2_dir_inode(d) && name_len == kstrlen(name) &&
                kmemcmp(ext2_dir_name(fs, d), name, name_len) == 0) {
                if (prev) ext2_dir_set_rec_len(fs, prev,
                    ext2_dir_rec_len(fs, prev) + rec_len);
                else ext2_dir_set_inode(d, 0);
                if (ext2_write_block(fs, bn, fs->block_buffer) != VFS_OK) return VFS_ERR_IO;
                ped->inode.i_mtime = ped->inode.i_ctime = ext2_now();
                return ext2_write_inode(fs, ped->inode_num, &ped->inode);
            }
            prev = d;
            pos += rec_len;
        }
    }
    return VFS_ERR_NOTFOUND;
}

static int ext2_dir_is_empty(struct vfs_inode *dir) {
    struct ext2_inode_data *ed = dir ? (struct ext2_inode_data*)dir->data : NULL;
    struct ext2_fs_data *fs = (dir && dir->mount) ?
        (struct ext2_fs_data*)dir->mount->data : NULL;
    if (!ed || !fs) return 0;
    u32 header = ext2_dir_header_size(fs);
    u32 max_blocks = 12u + fs->block_size / sizeof(u32);
    for (u32 bi = 0; bi < max_blocks && (u64)bi * fs->block_size < ed->inode.i_size; ++bi) {
        u32 bn = ext2_get_block(fs, &ed->inode, bi);
        if (!bn) continue;
        if (ext2_read_block(fs, bn, fs->block_buffer) < 0) return 0;
        u32 pos = 0;
        while (pos + header <= fs->block_size) {
            u8 *d = (u8*)fs->block_buffer + pos;
            u32 rec_len = ext2_dir_rec_len(fs, d);
            u32 name_len = ext2_dir_name_len(fs, d);
            if (rec_len < header || (rec_len & 3u) || pos + rec_len > fs->block_size ||
                name_len > rec_len - header) return 0;
            if (ext2_dir_inode(d) &&
                !(name_len == 1 && ext2_dir_name(fs, d)[0] == '.') &&
                !(name_len == 2 && ext2_dir_name(fs, d)[0] == '.' &&
                  ext2_dir_name(fs, d)[1] == '.')) return 0;
            pos += rec_len;
        }
    }
    return 1;
}

static int ext2_free_inode_blocks(struct ext2_fs_data *fs, struct ext2_inode *inode) {
    if (inode->i_block[13] || inode->i_block[14]) return VFS_ERR_NOTSUP;
    for (u32 i = 0; i < 12; ++i) {
        if (inode->i_block[i]) {
            int rc = ext2_free_block(fs, inode->i_block[i]);
            if (rc != VFS_OK) return rc;
            inode->i_block[i] = 0;
        }
    }
    if (inode->i_block[12]) {
        u32 ind = inode->i_block[12];
        u32 *entries = (u32*)kmalloc(fs->block_size);
        if (!entries) return VFS_ERR_NOMEM;
        if (ext2_read_block(fs, ind, fs->block_buffer) < 0) { kfree(entries); return VFS_ERR_IO; }
        kmemcpy(entries, fs->block_buffer, fs->block_size);
        for (u32 i = 0; i < fs->block_size / sizeof(u32); ++i) {
            if (entries[i]) {
                int rc = ext2_free_block(fs, entries[i]);
                if (rc != VFS_OK) { kfree(entries); return rc; }
            }
        }
        kfree(entries);
        int rc = ext2_free_block(fs, ind);
        if (rc != VFS_OK) return rc;
        inode->i_block[12] = 0;
    }
    inode->i_blocks = 0;
    inode->i_size = 0;
    return VFS_OK;
}

static int ext2_create_common(struct vfs_inode *parent, const char *name,
                              u32 mode, bool is_dir, struct vfs_inode **created) {
    struct ext2_inode_data *ped = parent ? (struct ext2_inode_data*)parent->data : NULL;
    struct ext2_fs_data *fs = (parent && parent->mount) ?
        (struct ext2_fs_data*)parent->mount->data : NULL;
    if (!ped || !fs || !fs->writable || !created || !name) return VFS_ERR_READONLY;
    if (!VFS_IS_DIR(parent->mode)) return VFS_ERR_NOTDIR;
    *created = NULL;
    u32 nlen = (u32)kstrlen(name);
    if (!nlen || nlen >= VFS_MAX_NAME || nlen > 255 ||
        kstrchr(name, '/') != NULL || kstrcmp(name, ".") == 0 || kstrcmp(name, "..") == 0)
        return VFS_ERR_INVAL;
    size_t existing;
    if (ext2_dir_find(parent, name, &existing) == VFS_OK) return VFS_ERR_EXISTS;

    u32 ino = 0;
    int rc = ext2_alloc_inode(fs, is_dir, &ino);
    if (rc != VFS_OK) return rc;
    struct ext2_inode child;
    kmemset(&child, 0, sizeof(child));
    child.i_mode = (u16)((is_dir ? EXT2_S_IFDIR : EXT2_S_IFREG) | (mode & 0x0FFF));
    child.i_uid = (u16)parent->uid;
    child.i_gid = (u16)parent->gid;
    child.i_links_count = is_dir ? 2 : 1;
    child.i_atime = child.i_ctime = child.i_mtime = ext2_now();

    u32 dir_block = 0;
    if (is_dir) {
        rc = ext2_alloc_block(fs, &dir_block);
        if (rc != VFS_OK) { (void)ext2_free_inode(fs, ino, true); return rc; }
        child.i_block[0] = dir_block;
        child.i_size = fs->block_size;
        child.i_blocks = fs->block_size / 512;
        kmemset(fs->block_buffer, 0, fs->block_size);
        u8 *dot = (u8*)fs->block_buffer;
        ext2_dir_init(fs, dot, ino, 12, ".", 1, EXT2_FT_DIR);
        u8 *dotdot = dot + 12;
        ext2_dir_init(fs, dotdot, parent->ino, fs->block_size - 12,
                      "..", 2, EXT2_FT_DIR);
        if (ext2_write_block(fs, dir_block, fs->block_buffer) != VFS_OK) {
            (void)ext2_free_block(fs, dir_block); (void)ext2_free_inode(fs, ino, true);
            return VFS_ERR_IO;
        }
    }
    rc = ext2_write_inode(fs, ino, &child);
    if (rc != VFS_OK) {
        if (dir_block) (void)ext2_free_block(fs, dir_block);
        (void)ext2_free_inode(fs, ino, is_dir);
        return rc;
    }
    rc = ext2_dir_add_entry(parent, name, ino, is_dir ? EXT2_FT_DIR : EXT2_FT_REG_FILE);
    if (rc != VFS_OK) {
        if (dir_block) (void)ext2_free_block(fs, dir_block);
        (void)ext2_free_inode_blocks(fs, &child);
        (void)ext2_free_inode(fs, ino, is_dir);
        return rc;
    }
    if (is_dir) {
        if (ped->inode.i_links_count != 0xFFFF) ped->inode.i_links_count++;
        ped->inode.i_ctime = ext2_now();
        rc = ext2_write_inode(fs, ped->inode_num, &ped->inode);
        if (rc != VFS_OK) return rc;
    }
    rc = ext2_load_inode(parent->mount, ino, created);
    if (rc != VFS_OK) return rc;
    (*created)->parent = parent->ino;
    if (parent->entry_count >= 64) parent->ops = &ext2_dir_ops;
    return VFS_OK;
}

static int ext2_create(struct vfs_inode *parent, const char *name, u32 mode,
                       struct vfs_inode **created) {
    return ext2_create_common(parent, name, mode, false, created);
}

static int ext2_mkdir(struct vfs_inode *parent, const char *name, u32 mode,
                      struct vfs_inode **created) {
    return ext2_create_common(parent, name, mode, true, created);
}

static int ext2_unlink(struct vfs_inode *parent, const char *name,
                       struct vfs_inode *target) {
    struct ext2_inode_data *ped = parent ? (struct ext2_inode_data*)parent->data : NULL;
    struct ext2_inode_data *ted = target ? (struct ext2_inode_data*)target->data : NULL;
    struct ext2_fs_data *fs = (parent && parent->mount) ?
        (struct ext2_fs_data*)parent->mount->data : NULL;
    if (!ped || !ted || !fs || !fs->writable) return VFS_ERR_READONLY;
    if (!VFS_IS_DIR(parent->mode)) return VFS_ERR_NOTDIR;
    if (kstrcmp(name, ".") == 0 || kstrcmp(name, "..") == 0) return VFS_ERR_PERM;
    if (ted->inode.i_block[13] || ted->inode.i_block[14]) return VFS_ERR_NOTSUP;
    bool is_dir = VFS_IS_DIR(target->mode);
    if (is_dir && !ext2_dir_is_empty(target)) return VFS_ERR_EXISTS;
    if (!is_dir && !VFS_IS_REG(target->mode)) return VFS_ERR_NOTSUP;
    int rc = ext2_dir_remove_entry(parent, name);
    if (rc != VFS_OK) return rc;
    rc = ext2_free_inode_blocks(fs, &ted->inode);
    if (rc != VFS_OK) return rc;
    ted->inode.i_dtime = ext2_now();
    ted->inode.i_links_count = 0;
    rc = ext2_write_inode(fs, ted->inode_num, &ted->inode);
    if (rc != VFS_OK) return rc;
    rc = ext2_free_inode(fs, ted->inode_num, is_dir);
    if (rc != VFS_OK) return rc;
    if (is_dir && ped->inode.i_links_count) ped->inode.i_links_count--;
    ped->inode.i_ctime = ext2_now();
    return ext2_write_inode(fs, ped->inode_num, &ped->inode);
}

static int ext2_truncate(struct vfs_inode *inode) {
    struct ext2_inode_data *ed = inode ? (struct ext2_inode_data*)inode->data : NULL;
    struct ext2_fs_data *fs = (inode && inode->mount) ?
        (struct ext2_fs_data*)inode->mount->data : NULL;
    if (!ed || !fs || !fs->writable || !VFS_IS_REG(inode->mode)) return VFS_ERR_READONLY;
    int rc = ext2_free_inode_blocks(fs, &ed->inode);
    if (rc != VFS_OK) return rc;
    ed->inode.i_mtime = ed->inode.i_ctime = ext2_now();
    rc = ext2_write_inode(fs, ed->inode_num, &ed->inode);
    if (rc == VFS_OK) {
        inode->size = 0;
        inode->mtime = ed->inode.i_mtime;
        inode->ctime = ed->inode.i_ctime;
    }
    return rc;
}

static int ext2_file_read(struct vfs_inode *inode, void *buf, size_t size, size_t offset) {
    struct ext2_inode_data *ed = (struct ext2_inode_data*)inode->data;
    struct ext2_fs_data *fs = (struct ext2_fs_data*)inode->mount->data;
    if (!ed || !fs || offset >= inode->size) return 0;
    if ((u64)offset + size > inode->size) size = (size_t)(inode->size - offset);
    u8 *out = (u8*)buf;
    size_t done = 0;
    while (done < size) {
        u32 bi = (u32)((offset + done) / fs->block_size);
        u32 bo = (u32)((offset + done) % fs->block_size);
        u32 bn = ext2_get_block(fs, &ed->inode, bi);
        size_t take = fs->block_size - bo;
        if (take > size - done) take = size - done;
        if (!bn) { kmemset(out + done, 0, take); }
        else {
            if (ext2_read_block(fs, bn, fs->block_buffer) < 0) return done ? (int)done : VFS_ERR_IO;
            kmemcpy(out + done, (u8*)fs->block_buffer + bo, take);
        }
        done += take;
    }
    return (int)done;
}

static int ext2_dir_readdir(struct vfs_inode *inode, size_t entry, char *name, size_t *inode_out) {
    struct ext2_inode_data *ed = (struct ext2_inode_data*)inode->data;
    struct ext2_fs_data *fs = (struct ext2_fs_data*)inode->mount->data;
    if (!ed || !fs || !VFS_IS_DIR(inode->mode)) return VFS_ERR_NOTDIR;
    size_t idx = 0;
    u32 header = ext2_dir_header_size(fs);
    for (u32 bi = 0, off = 0; off < inode->size; bi++, off += fs->block_size) {
        u32 bn = ext2_get_block(fs, &ed->inode, bi);
        if (!bn) continue;
        if (ext2_read_block(fs, bn, fs->block_buffer) < 0) return VFS_ERR_IO;
        u32 pos = 0;
        while (pos + header <= fs->block_size) {
            u8 *d = (u8*)fs->block_buffer + pos;
            u32 rec_len = ext2_dir_rec_len(fs, d);
            u32 name_len = ext2_dir_name_len(fs, d);
            if (rec_len < header || (rec_len & 3u) || pos + rec_len > fs->block_size ||
                name_len > rec_len - header) break;
            u32 ino = ext2_dir_inode(d);
            if (ino) {
                if (idx == entry) {
                    size_t n = name_len < VFS_MAX_NAME - 1 ? name_len : VFS_MAX_NAME - 1;
                    kmemcpy(name, ext2_dir_name(fs, d), n);
                    name[n] = 0;
                    *inode_out = ino;
                    return VFS_OK;
                }
                idx++;
            }
            pos += rec_len;
        }
    }
    return VFS_ERR_NOTFOUND;
}

static int ext2_dir_find(struct vfs_inode *inode, const char *name, size_t *inode_out) {
    if (!VFS_IS_DIR(inode->mode)) return VFS_ERR_NOTDIR;
    size_t i = 0; char n[VFS_MAX_NAME]; size_t ino;
    while (ext2_dir_readdir(inode, i++, n, &ino) == VFS_OK) {
        if (kstrcmp(n, name) == 0) { *inode_out = ino; return VFS_OK; }
    }
    return VFS_ERR_NOTFOUND;
}

/* Populate the VFS directory cache once. */
static int ext2_cache_dir(struct vfs_inode *v, struct ext2_fs_data *fs) {
    if (!v || !fs || !VFS_IS_DIR(v->mode)) return 0;
    struct ext2_inode_data *ed = (struct ext2_inode_data*)v->data;
    if (!ed) return 0;

    int count = 0;
    int overflow = 0;
    u32 header = ext2_dir_header_size(fs);
    for (u32 bi = 0, off = 0; off < v->size; bi++, off += fs->block_size) {
        u32 bn = ext2_get_block(fs, &ed->inode, bi);
        if (!bn) continue;
        if (ext2_read_block(fs, bn, fs->block_buffer) < 0) return VFS_ERR_IO;
        u32 pos = 0;
        while (pos + header <= fs->block_size) {
            u8 *d = (u8*)fs->block_buffer + pos;
            u32 rec_len = ext2_dir_rec_len(fs, d);
            u32 name_len = ext2_dir_name_len(fs, d);
            if (rec_len < header || (rec_len & 3u) || pos + rec_len > fs->block_size ||
                name_len > rec_len - header) break;
            u32 ino = ext2_dir_inode(d);
            if (ino) {
                if (count < 64) {
                    size_t n = name_len < VFS_MAX_NAME - 1 ? name_len : VFS_MAX_NAME - 1;
                    kmemcpy(v->entries[count].name, ext2_dir_name(fs, d), n);
                    v->entries[count].name[n] = 0;
                    v->entries[count].inode_num = ino;
                    count++;
                } else {
                    overflow = 1;
                    break;
                }
            }
            pos += rec_len;
        }
        if (overflow) break;
    }
    v->entry_count = count;
    return overflow ? 1 : 0;
}

static struct vfs_inode_ops ext2_dir_ops = {
    .read = NULL, .write = NULL, .readdir = ext2_dir_readdir, .find = ext2_dir_find,
};
static struct vfs_inode_ops ext2_file_ops = {
    .read = ext2_file_read, .write = ext2_file_write, .readdir = NULL, .find = NULL,
};

static int ext2_load_inode(struct vfs_mount *mount, u32 inode_num, struct vfs_inode **out) {
    struct ext2_fs_data *fs = (struct ext2_fs_data*)mount->data;
    if (!fs || !out) return VFS_ERR_INVAL;
    struct ext2_inode_data *ed = (struct ext2_inode_data*)kmalloc(sizeof(*ed));
    struct vfs_inode *v = (struct vfs_inode*)kmalloc(sizeof(*v));
    if (!ed || !v) { if (ed) kfree(ed); if (v) kfree(v); return VFS_ERR_NOMEM; }
    kmemset(ed, 0, sizeof(*ed)); kmemset(v, 0, sizeof(*v));
    if (ext2_read_inode(fs, inode_num, &ed->inode) < 0) { kfree(ed); kfree(v); return VFS_ERR_NOTFOUND; }
    ed->inode_num = inode_num;
    v->ino = inode_num;
    v->data = ed;
    v->mount = mount;
    ext2_inode_to_vfs(&ed->inode, v);
    v->ops = VFS_IS_DIR(v->mode) ? &ext2_dir_ops : &ext2_file_ops;
    if VFS_IS_DIR(v->mode) {
        int cache_rc = ext2_cache_dir(v, fs);
        if (cache_rc < 0) { kfree(ed); kfree(v); return cache_rc; }
        if (cache_rc == 0) {
            /* Cached directories use the generic VFS entries/readdir path. */
            v->ops = NULL;
        }
    }
    *out = v;
    return VFS_OK;
}

static bool ext2_pinex_reserved_bitmap_valid(struct ext2_fs_data *fs) {
    if (!fs || !fs->pinex_layout || fs->bitmap_bits != 8192u ||
        fs->super.s_first_ino != 11u || fs->super.s_free_blocks_count > fs->super.s_blocks_count ||
        fs->super.s_free_inodes_count > fs->super.s_inodes_count)
        return false;

    if (fs->pinex_legacy_layout) {
        const u32 first_data_block = 1029u;
        if (fs->total_groups != 1 || fs->bgd_blocks != 1 ||
            fs->bg_desc[0].bg_block_bitmap != 3u ||
            fs->bg_desc[0].bg_inode_bitmap != 4u ||
            fs->bg_desc[0].bg_inode_table != 5u ||
            fs->super.s_free_blocks_count > (8192u - first_data_block) ||
            fs->bg_desc[0].bg_free_blocks_count != fs->super.s_free_blocks_count ||
            fs->bg_desc[0].bg_free_inodes_count != fs->super.s_free_inodes_count)
            return false;
        if (ext2_read_block(fs, 3u, fs->block_buffer) < 0) return false;
        const u8 *bitmap = (const u8*)fs->block_buffer;
        for (u32 block = 0; block < first_data_block; ++block)
            if (!(bitmap[block >> 3] & (u8)(1u << (block & 7)))) return false;
        return true;
    }

    /* New native format: plain ext2-compatible groups and 8-byte dirents. */
    if (fs->block_size != 1024u || fs->super.s_blocks_count != 32768u ||
        fs->super.s_inodes_count != 8192u || fs->super.s_first_data_block != 1u ||
        fs->blocks_per_group != 8192u || fs->inodes_per_group != 2048u ||
        fs->total_groups != 4u || fs->bgd_blocks != 1u ||
        fs->super.s_feature_compat || fs->super.s_feature_incompat != 0x0002u ||
        fs->super.s_feature_ro_compat)
        return false;

    const u32 inode_table_blocks =
        (fs->inodes_per_group * fs->inode_size + fs->block_size - 1u) / fs->block_size;
    u32 free_blocks_total = 0;
    u32 free_inodes_total = 0;
    for (u32 g = 0; g < fs->total_groups; ++g) {
        u32 first_block = fs->super.s_first_data_block + g * fs->blocks_per_group;
        u32 block_span = fs->super.s_blocks_count - first_block;
        if (block_span > fs->blocks_per_group) block_span = fs->blocks_per_group;
        u32 first_inode_index = g * fs->inodes_per_group;
        u32 inode_span = fs->super.s_inodes_count - first_inode_index;
        if (inode_span > fs->inodes_per_group) inode_span = fs->inodes_per_group;

        struct ext2_block_group *gd = &fs->bg_desc[g];
        if (gd->bg_block_bitmap != first_block + 2u ||
            gd->bg_inode_bitmap != first_block + 3u ||
            gd->bg_inode_table != first_block + 4u ||
            (u64)gd->bg_inode_table + inode_table_blocks > (u64)first_block + block_span)
            return false;

        if (ext2_read_block(fs, gd->bg_block_bitmap, fs->block_buffer) < 0) return false;
        const u8 *bb = (const u8*)fs->block_buffer;
        u32 group_free_blocks = 0;
        for (u32 bit = 0; bit < block_span; ++bit) {
            bool used = (bb[bit >> 3] & (u8)(1u << (bit & 7))) != 0;
            if (bit < 4u + inode_table_blocks && !used) return false;
            if (!used) group_free_blocks++;
        }
        for (u32 bit = block_span; bit < fs->bitmap_bits; ++bit)
            if (!(bb[bit >> 3] & (u8)(1u << (bit & 7)))) return false;
        if (group_free_blocks != gd->bg_free_blocks_count) return false;
        free_blocks_total += group_free_blocks;

        if (ext2_read_block(fs, gd->bg_inode_bitmap, fs->block_buffer) < 0) return false;
        const u8 *ib = (const u8*)fs->block_buffer;
        u32 group_free_inodes = 0;
        for (u32 bit = 0; bit < inode_span; ++bit) {
            bool used = (ib[bit >> 3] & (u8)(1u << (bit & 7))) != 0;
            if (g == 0 && bit < 10u && !used) return false;
            if (!used) group_free_inodes++;
        }
        for (u32 bit = inode_span; bit < fs->bitmap_bits; ++bit)
            if (!(ib[bit >> 3] & (u8)(1u << (bit & 7)))) return false;
        if (group_free_inodes != gd->bg_free_inodes_count) return false;
        free_inodes_total += group_free_inodes;
    }
    return free_blocks_total == fs->super.s_free_blocks_count &&
           free_inodes_total == fs->super.s_free_inodes_count;
}

int ext2_mount(struct vfs_mount *mount) {
    if (!mount || !mount->block_dev) return VFS_ERR_INVAL;
    struct block_device *bdev = mount->block_dev;
    if (bdev->sector_size != 512 && bdev->sector_size != 1024 &&
        bdev->sector_size != 2048 && bdev->sector_size != 4096)
        return VFS_ERR_NOTSUP;

    struct ext2_fs_data *fs = (struct ext2_fs_data*)kmalloc(sizeof(*fs));
    if (!fs) return VFS_ERR_NOMEM;
    kmemset(fs, 0, sizeof(*fs));
    fs->bdev = bdev;
    fs->block_buffer = kmalloc(65536);
    if (!fs->block_buffer) { kfree(fs); return VFS_ERR_NOMEM; }

    /* The superblock starts at byte 1024. Read the full 1 KiB region. */
    if (block_read(bdev, 2, 2, fs->block_buffer) != 0) {
        kfree(fs->block_buffer); kfree(fs); return VFS_ERR_IO;
    }
    kmemcpy(&fs->super, (u8*)fs->block_buffer, sizeof(fs->super));
    if (fs->super.s_magic != EXT2_SUPER_MAGIC || fs->super.s_log_block_size > 6) {
        kfree(fs->block_buffer); kfree(fs); return VFS_ERR_NOTFOUND;
    }

    fs->block_size = 1024U << fs->super.s_log_block_size;
    if (fs->block_size < 1024 || fs->block_size > 65536 ||
        (fs->block_size % bdev->sector_size) != 0 ||
        !fs->super.s_blocks_count || !fs->super.s_inodes_count ||
        !fs->super.s_blocks_per_group || !fs->super.s_inodes_per_group) {
        kfree(fs->block_buffer); kfree(fs); return VFS_ERR_NOTSUP;
    }

    fs->blocks_per_group = fs->super.s_blocks_per_group;
    fs->inodes_per_group = fs->super.s_inodes_per_group;
    fs->inode_size = fs->super.s_inode_size ? fs->super.s_inode_size : EXT2_INODE_SIZE;
    if (fs->inode_size < sizeof(struct ext2_inode) ||
        fs->inode_size > fs->block_size ||
        fs->super.s_first_data_block >= fs->super.s_blocks_count) {
        kfree(fs->block_buffer); kfree(fs); return VFS_ERR_NOTSUP;
    }

    fs->bitmap_bits = fs->block_size * 8u;
    fs->desc_per_block = fs->block_size / sizeof(struct ext2_block_group);
    fs->total_groups = (fs->super.s_blocks_count - fs->super.s_first_data_block +
                        fs->blocks_per_group - 1) / fs->blocks_per_group;
    if (!fs->total_groups || fs->total_groups > 1024) {
        kfree(fs->block_buffer); kfree(fs); return VFS_ERR_NOTSUP;
    }

    fs->bgd_start = (fs->block_size == 1024) ? 2 : 1;
    fs->bgd_blocks = (fs->total_groups + fs->desc_per_block - 1) /
                     fs->desc_per_block;
    if (!fs->bgd_blocks || fs->bgd_blocks > 1024 ||
        (u64)fs->bgd_start + fs->bgd_blocks > fs->super.s_blocks_count) {
        kfree(fs->block_buffer); kfree(fs); return VFS_ERR_NOTSUP;
    }

    usize bgd_bytes = (usize)fs->bgd_blocks * fs->block_size;
    fs->bg_desc = (struct ext2_block_group*)kmalloc(bgd_bytes);
    if (!fs->bg_desc) { kfree(fs->block_buffer); kfree(fs); return VFS_ERR_NOMEM; }
    kmemset(fs->bg_desc, 0, bgd_bytes);
    for (u32 i = 0; i < fs->bgd_blocks; ++i) {
        if (ext2_read_block(fs, fs->bgd_start + i,
                            (u8*)fs->bg_desc + (usize)i * fs->block_size) < 0) {
            kfree(fs->bg_desc); kfree(fs->block_buffer); kfree(fs); return VFS_ERR_IO;
        }
    }

    /* Only the Pinex UUID/label and known geometries are writable.
       Legacy images retain the private 10-byte dirent reader; new images use
       standards-compliant ext2 group and directory layouts. */
    bool pinex_identity =
        (fs->block_size == 1024u) &&
        (fs->super.s_first_data_block == 1u) &&
        (fs->inode_size == EXT2_INODE_SIZE) &&
        (fs->super.s_blocks_count == 32768u) &&
        (fs->super.s_inodes_count == 8192u) &&
        (kmemcmp(fs->super.s_uuid, "PINEX-STAGE2", 12) == 0) &&
        (kmemcmp(fs->super.s_volume_name, "pinex-root", 10) == 0);

    fs->pinex_legacy_layout = pinex_identity &&
        fs->total_groups == 1u &&
        fs->super.s_blocks_per_group == 32768u &&
        fs->super.s_inodes_per_group == 8192u;
    fs->pinex_layout = pinex_identity &&
        (fs->pinex_legacy_layout ||
         (fs->total_groups == 4u && fs->super.s_blocks_per_group == 8192u &&
          fs->super.s_inodes_per_group == 2048u));

    u64 sectors_per_fs_block = fs->block_size / bdev->sector_size;
    bool device_covers_volume = sectors_per_fs_block != 0 &&
        (u64)fs->super.s_blocks_count * sectors_per_fs_block <= bdev->sector_count;
    fs->writable = fs->pinex_layout && device_covers_volume &&
        !(bdev->flags & BLOCK_FLAG_READONLY) && bdev->ops && bdev->ops->write &&
        bdev->sector_size == 512 && fs->bitmap_bits == 8192u &&
        ext2_pinex_reserved_bitmap_valid(fs);

    mount->data = fs;
    mount->read_only = !fs->writable;
    vga_puts("[ext2] mounted ", ATTR_DEFAULT);
    vga_puts(bdev->name, ATTR_DEFAULT);
    if (fs->writable) vga_puts(" (Pinex read-write)", ATTR_DEFAULT);
    else vga_puts(" (read-only)", ATTR_DEFAULT);
    vga_putln("", ATTR_DEFAULT);
    return VFS_OK;
}

int ext2_unmount(struct vfs_mount *mount) {
    struct ext2_fs_data *fs = mount ? (struct ext2_fs_data*)mount->data : NULL;
    if (fs) { if (fs->bg_desc) kfree(fs->bg_desc); if (fs->block_buffer) kfree(fs->block_buffer); kfree(fs); }
    if (mount) mount->data = NULL;
    return VFS_OK;
}

int ext2_root(struct vfs_mount *mount, struct vfs_inode **inode) {
    return ext2_load_inode(mount, 2, inode);
}

struct vfs_fs_ops ext2_fs_ops = {
    .mount = ext2_mount,
    .unmount = ext2_unmount,
    .root = ext2_root,
    .load_inode = ext2_load_inode,
    .create = ext2_create,
    .mkdir = ext2_mkdir,
    .unlink = ext2_unlink,
    .truncate = ext2_truncate,
};
