#include "fat32.h"
#include <string.h>
#include <mm.h>
#include <vga.h>
#include <rtc.h>

/* FAT32 uses 32-byte directory records and 28-bit FAT entries.  The VFS
 * currently exposes 63-byte names, so this driver writes VFAT long names for
 * those names while keeping the on-disk short alias standards-compliant. */
#define FAT32_MAX_NODES          1024u
#define FAT32_MAX_CLUSTER_SIZE   65536u
#define FAT32_EOC                0x0FFFFFF8u
#define FAT32_BAD                0x0FFFFFF7u
#define FAT32_MASK               0x0FFFFFFFu
#define FAT32_ATTR_READ_ONLY     0x01u
#define FAT32_ATTR_HIDDEN        0x02u
#define FAT32_ATTR_SYSTEM        0x04u
#define FAT32_ATTR_VOLUME_ID     0x08u
#define FAT32_ATTR_DIRECTORY     0x10u
#define FAT32_ATTR_ARCHIVE       0x20u
#define FAT32_ATTR_LFN           0x0Fu
#define FAT32_FSINFO_UNKNOWN     0xFFFFFFFFu

struct fat32_node {
    bool used;
    u32 cluster;
    u32 size;
    u32 parent;
    u32 dir_slot;       /* global 32-byte slot index in the parent directory */
    u8 attr;
    u8 lfn_count;
};

struct fat32_fs {
    struct block_device *bdev;
    u32 bytes_per_sector;
    u32 sectors_per_cluster;
    u32 reserved_sectors;
    u32 fats;
    u32 fat_size;
    u32 fat_lba;         /* first FAT; reads use this copy */
    u32 data_lba;
    u32 root_cluster;
    u32 total_sectors;
    u32 total_clusters;
    u32 max_cluster;
    u32 fsinfo_sector;
    u32 free_clusters;
    u32 next_free;
    u32 ext_flags;
    u32 active_fat;
    bool mirrored_fats;
    bool writable;
    u8 *sector_buf;
    u8 *cluster_buf;
    struct fat32_node nodes[FAT32_MAX_NODES];
};

static u16 rd16(const u8 *p) {
    return (u16)p[0] | ((u16)p[1] << 8);
}

static u32 rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void wr16(u8 *p, u16 v) {
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
}

static void wr32(u8 *p, u32 v) {
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
    p[2] = (u8)(v >> 16);
    p[3] = (u8)(v >> 24);
}

static bool is_power_of_two(u32 v) {
    return v && !(v & (v - 1));
}

static u32 cluster_bytes(const struct fat32_fs *fs) {
    return fs->bytes_per_sector * fs->sectors_per_cluster;
}

static int read_sectors(struct fat32_fs *fs, u64 lba, u32 count, void *buf) {
    if (!fs || !fs->bdev || !buf || !count ||
        lba > fs->bdev->sector_count ||
        (u64)count > fs->bdev->sector_count - lba)
        return VFS_ERR_IO;
    return block_read(fs->bdev, lba, count, buf) == 0 ? VFS_OK : VFS_ERR_IO;
}

static int write_sectors(struct fat32_fs *fs, u64 lba, u32 count, const void *buf) {
    if (!fs || !fs->writable || !fs->bdev || !buf || !count ||
        lba > fs->bdev->sector_count ||
        (u64)count > fs->bdev->sector_count - lba)
        return VFS_ERR_IO;
    return block_write(fs->bdev, lba, count, buf) == 0 ? VFS_OK : VFS_ERR_IO;
}

static struct fat32_node *node_get(struct fat32_fs *fs, u32 ino) {
    if (!fs || ino == 0 || ino > FAT32_MAX_NODES) return NULL;
    if (!fs->nodes[ino - 1].used) return NULL;
    return &fs->nodes[ino - 1];
}

static int node_alloc(struct fat32_fs *fs, u32 cluster, u32 size, u8 attr,
                      u32 parent, u32 dir_slot, u8 lfn_count, u32 *ino_out) {
    if (!fs || !ino_out) return VFS_ERR_INVAL;

    /* A path lookup and readdir must not consume a new kernel node every time. */
    if (parent) {
        for (u32 i = 0; i < FAT32_MAX_NODES; ++i) {
            struct fat32_node *n = &fs->nodes[i];
            if (n->used && n->parent == parent && n->dir_slot == dir_slot) {
                n->cluster = cluster;
                n->size = size;
                n->attr = attr;
                n->lfn_count = lfn_count;
                *ino_out = i + 1;
                return VFS_OK;
            }
        }
    }

    for (u32 i = 0; i < FAT32_MAX_NODES; ++i) {
        if (!fs->nodes[i].used) {
            struct fat32_node *n = &fs->nodes[i];
            n->used = true;
            n->cluster = cluster;
            n->size = size;
            n->attr = attr;
            n->parent = parent;
            n->dir_slot = dir_slot;
            n->lfn_count = lfn_count;
            *ino_out = i + 1;
            return VFS_OK;
        }
    }
    return VFS_ERR_FULL;
}

static u32 fat_copy_lba(struct fat32_fs *fs, u32 copy) {
    return fs->reserved_sectors + copy * fs->fat_size;
}

static u32 fat_read(struct fat32_fs *fs, u32 cluster) {
    if (!fs || cluster > fs->max_cluster) return FAT32_BAD;
    u64 byte_off = (u64)cluster * 4u;
    u32 sector = fs->fat_lba + (u32)(byte_off / fs->bytes_per_sector);
    u32 offset = (u32)(byte_off % fs->bytes_per_sector);
    if (offset > fs->bytes_per_sector - 4u ||
        read_sectors(fs, sector, 1, fs->sector_buf) != VFS_OK)
        return FAT32_BAD;
    return rd32(fs->sector_buf + offset) & FAT32_MASK;
}

static int fat_write(struct fat32_fs *fs, u32 cluster, u32 value) {
    if (!fs || !fs->writable || cluster < 2 || cluster > fs->max_cluster)
        return VFS_ERR_INVAL;
    u64 byte_off = (u64)cluster * 4u;
    u32 rel_sector = (u32)(byte_off / fs->bytes_per_sector);
    u32 offset = (u32)(byte_off % fs->bytes_per_sector);
    if (offset > fs->bytes_per_sector - 4u || rel_sector >= fs->fat_size)
        return VFS_ERR_IO;

    u32 copies = fs->mirrored_fats ? fs->fats : 1u;
    for (u32 i = 0; i < copies; ++i) {
        u32 copy = fs->mirrored_fats ? i : fs->active_fat;
        u32 lba = fat_copy_lba(fs, copy) + rel_sector;
        if (read_sectors(fs, lba, 1, fs->sector_buf) != VFS_OK)
            return VFS_ERR_IO;
        u32 old = rd32(fs->sector_buf + offset);
        wr32(fs->sector_buf + offset, (old & 0xF0000000u) | (value & FAT32_MASK));
        if (write_sectors(fs, lba, 1, fs->sector_buf) != VFS_OK)
            return VFS_ERR_IO;
    }
    return VFS_OK;
}

static u32 cluster_lba(struct fat32_fs *fs, u32 cluster) {
    return fs->data_lba + (cluster - 2u) * fs->sectors_per_cluster;
}

static int read_cluster(struct fat32_fs *fs, u32 cluster) {
    if (!fs || cluster < 2 || cluster > fs->max_cluster) return VFS_ERR_IO;
    return read_sectors(fs, cluster_lba(fs, cluster), fs->sectors_per_cluster,
                        fs->cluster_buf);
}

static int write_cluster(struct fat32_fs *fs, u32 cluster) {
    if (!fs || cluster < 2 || cluster > fs->max_cluster) return VFS_ERR_IO;
    return write_sectors(fs, cluster_lba(fs, cluster), fs->sectors_per_cluster,
                         fs->cluster_buf);
}

static void fsinfo_update(struct fat32_fs *fs) {
    if (!fs || !fs->writable || fs->fsinfo_sector == 0xFFFFu ||
        fs->fsinfo_sector >= fs->reserved_sectors)
        return;
    if (read_sectors(fs, fs->fsinfo_sector, 1, fs->sector_buf) != VFS_OK)
        return;
    if (rd32(fs->sector_buf) != 0x41615252u ||
        rd32(fs->sector_buf + 484) != 0x61417272u ||
        rd32(fs->sector_buf + 508) != 0xAA550000u)
        return;
    wr32(fs->sector_buf + 488, fs->free_clusters);
    wr32(fs->sector_buf + 492, fs->next_free);
    (void)write_sectors(fs, fs->fsinfo_sector, 1, fs->sector_buf);
}

static int alloc_cluster(struct fat32_fs *fs, u32 *out) {
    if (!fs || !out || !fs->writable) return VFS_ERR_READONLY;
    u32 start = fs->next_free;
    if (start < 2 || start > fs->max_cluster) start = 2;
    u32 c = start;
    bool wrapped = false;

    for (;;) {
        u32 value = fat_read(fs, c);
        if (value == 0) {
            int rc = fat_write(fs, c, FAT32_MASK);
            if (rc != VFS_OK) return rc;
            kmemset(fs->cluster_buf, 0, cluster_bytes(fs));
            if (write_cluster(fs, c) != VFS_OK) {
                (void)fat_write(fs, c, 0);
                return VFS_ERR_IO;
            }
            if (fs->free_clusters != FAT32_FSINFO_UNKNOWN && fs->free_clusters)
                fs->free_clusters--;
            fs->next_free = c + 1;
            if (fs->next_free > fs->max_cluster) fs->next_free = 2;
            fsinfo_update(fs);
            *out = c;
            return VFS_OK;
        }
        c++;
        if (c > fs->max_cluster) {
            if (wrapped) break;
            c = 2;
            wrapped = true;
        }
        if (wrapped && c >= start) break;
    }
    return VFS_ERR_FULL;
}

static int free_chain(struct fat32_fs *fs, u32 first) {
    if (!fs || !fs->writable) return VFS_ERR_READONLY;
    if (first < 2) return VFS_OK;
    u32 cluster = first;
    for (u32 guard = 0; guard < fs->total_clusters; ++guard) {
        if (cluster < 2 || cluster > fs->max_cluster || cluster == FAT32_BAD)
            return VFS_ERR_IO;
        u32 next = fat_read(fs, cluster);
        if (fat_write(fs, cluster, 0) != VFS_OK) return VFS_ERR_IO;
        if (fs->free_clusters != FAT32_FSINFO_UNKNOWN &&
            fs->free_clusters < fs->total_clusters)
            fs->free_clusters++;
        if (next >= FAT32_EOC) {
            fsinfo_update(fs);
            return VFS_OK;
        }
        if (next < 2 || next > fs->max_cluster || next == FAT32_BAD)
            return VFS_ERR_IO;
        cluster = next;
    }
    return VFS_ERR_IO;
}

static int name_equal(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'a' && ca <= 'z') ca -= 32;
        if (cb >= 'a' && cb <= 'z') cb -= 32;
        if (ca != cb) return 0;
    }
    return *a == 0 && *b == 0;
}

static u8 short_checksum(const u8 *name11) {
    u8 sum = 0;
    for (u32 i = 0; i < 11; ++i)
        sum = (u8)(((sum & 1u) ? 0x80u : 0u) + (sum >> 1) + name11[i]);
    return sum;
}

static void short_name(const u8 *e, char *out, size_t cap) {
    size_t n = 0;
    bool lower_base = (e[12] & 0x08u) != 0;
    bool lower_ext = (e[12] & 0x10u) != 0;
    for (u32 i = 0; i < 8 && n + 1 < cap; ++i) {
        if (e[i] == ' ') break;
        char c = (char)e[i];
        if (lower_base && c >= 'A' && c <= 'Z') c = (char)(c + 32);
        out[n++] = c;
    }
    bool has_ext = false;
    for (u32 i = 0; i < 3; ++i) if (e[8 + i] != ' ') has_ext = true;
    if (has_ext && n + 1 < cap) out[n++] = '.';
    for (u32 i = 0; i < 3 && n + 1 < cap; ++i) {
        if (e[8 + i] == ' ') break;
        char c = (char)e[8 + i];
        if (lower_ext && c >= 'A' && c <= 'Z') c = (char)(c + 32);
        out[n++] = c;
    }
    out[n] = 0;
}

static void lfn_decode_entry(const u8 *e, char *out, size_t cap) {
    const u8 *fields[3] = { e + 1, e + 14, e + 28 };
    const u32 counts[3] = { 5, 6, 2 };
    const u32 field_base[3] = { 0, 5, 11 };
    u32 base = ((u32)(e[0] & 0x1Fu) - 1u) * 13u;
    for (u32 f = 0; f < 3; ++f) {
        for (u32 i = 0; i < counts[f]; ++i) {
            u32 pos = base + field_base[f] + i;
            u16 ch = rd16(fields[f] + i * 2u);
            if (pos >= cap - 1) continue;
            if (ch == 0x0000u) {
                out[pos] = 0;
            } else if (ch == 0xFFFFu) {
                if (out[pos] == 0) continue;
                out[pos] = 0;
            } else {
                out[pos] = (ch < 0x80u) ? (char)ch : '?';
            }
        }
    }
    out[cap - 1] = 0;
}

static u32 slot_cluster_count(struct fat32_fs *fs) {
    return cluster_bytes(fs) / 32u;
}

/* Resolve a directory slot by its linear 32-byte entry index.  When extend is
 * true, append zeroed clusters as necessary and link them into the directory. */
static int dir_slot_locate(struct fat32_fs *fs, u32 dir_cluster, u32 slot,
                           bool extend, u32 *cluster_out, u32 *offset_out) {
    if (!fs || dir_cluster < 2 || !cluster_out || !offset_out) return VFS_ERR_INVAL;
    u32 per_cluster = slot_cluster_count(fs);
    u32 skip = slot / per_cluster;
    u32 offset = (slot % per_cluster) * 32u;
    u32 cluster = dir_cluster;

    for (u32 i = 0; i < skip; ++i) {
        u32 next = fat_read(fs, cluster);
        if (next >= FAT32_EOC) {
            if (!extend) return VFS_ERR_NOTFOUND;
            u32 fresh;
            int rc = alloc_cluster(fs, &fresh);
            if (rc != VFS_OK) return rc;
            rc = fat_write(fs, cluster, fresh);
            if (rc != VFS_OK) {
                (void)fat_write(fs, fresh, 0);
                return rc;
            }
            next = fresh;
        }
        if (next < 2 || next > fs->max_cluster || next == FAT32_BAD)
            return VFS_ERR_IO;
        cluster = next;
    }
    *cluster_out = cluster;
    *offset_out = offset;
    return VFS_OK;
}

static int dir_read_slot(struct fat32_fs *fs, u32 dir_cluster, u32 slot, u8 out[32]) {
    u32 cluster, offset;
    int rc = dir_slot_locate(fs, dir_cluster, slot, false, &cluster, &offset);
    if (rc != VFS_OK) return rc;
    if (read_cluster(fs, cluster) != VFS_OK) return VFS_ERR_IO;
    kmemcpy(out, fs->cluster_buf + offset, 32);
    return VFS_OK;
}

static int dir_write_slot(struct fat32_fs *fs, u32 dir_cluster, u32 slot,
                          const u8 entry[32], bool extend) {
    u32 cluster, offset;
    int rc = dir_slot_locate(fs, dir_cluster, slot, extend, &cluster, &offset);
    if (rc != VFS_OK) return rc;
    if (read_cluster(fs, cluster) != VFS_OK) return VFS_ERR_IO;
    kmemcpy(fs->cluster_buf + offset, entry, 32);
    return write_cluster(fs, cluster);
}

static int scan_dir_for(struct vfs_inode *inode, const char *want,
                        size_t wanted_entry, u32 *found_ino,
                        char *found_name, size_t cap) {
    if (!inode || !inode->mount) return VFS_ERR_INVAL;
    struct fat32_fs *fs = (struct fat32_fs*)inode->mount->data;
    struct fat32_node *dir = node_get(fs, inode->ino);
    if (!dir || !(dir->attr & FAT32_ATTR_DIRECTORY)) return VFS_ERR_NOTDIR;

    u32 cluster = dir->cluster;
    char lfn[260];
    kmemset(lfn, 0, sizeof(lfn));
    u32 lfn_expected = 0;
    u32 lfn_count = 0;
    u8 lfn_sum = 0;
    size_t logical_index = 0;
    u32 slot_index = 0;
    u32 guard = 0;

    while (cluster >= 2 && cluster <= fs->max_cluster &&
           guard++ < fs->total_clusters + 1u) {
        if (read_cluster(fs, cluster) != VFS_OK) return VFS_ERR_IO;
        u32 bytes = cluster_bytes(fs);
        for (u32 off = 0; off + 32u <= bytes; off += 32u, ++slot_index) {
            const u8 *e = fs->cluster_buf + off;
            if (e[0] == 0x00) return VFS_ERR_NOTFOUND;
            if (e[0] == 0xE5) {
                lfn_expected = lfn_count = 0;
                continue;
            }
            if (e[11] == FAT32_ATTR_LFN) {
                u8 seq = e[0];
                u32 ord = seq & 0x1Fu;
                if (seq & 0x40u) {
                    kmemset(lfn, 0, sizeof(lfn));
                    lfn_expected = ord;
                    lfn_count = 0;
                    lfn_sum = e[13];
                }
                if (ord == 0 || ord > 20 || ord != lfn_expected || e[13] != lfn_sum) {
                    lfn_expected = lfn_count = 0;
                    continue;
                }
                lfn_decode_entry(e, lfn, sizeof(lfn));
                lfn_count++;
                lfn_expected--;
                continue;
            }

            if (e[11] & FAT32_ATTR_VOLUME_ID) {
                lfn_expected = lfn_count = 0;
                continue;
            }

            char name[260];
            bool valid_lfn = lfn_count && lfn_expected == 0 &&
                             lfn_sum == short_checksum(e);
            if (valid_lfn) {
                kstrncpy(name, lfn, sizeof(name) - 1);
                name[sizeof(name) - 1] = 0;
            } else {
                short_name(e, name, sizeof(name));
            }
            u8 entry_lfn_count = valid_lfn ? (u8)lfn_count : 0;
            lfn_expected = lfn_count = 0;

            if ((name[0] == '.' && name[1] == 0) ||
                (name[0] == '.' && name[1] == '.' && name[2] == 0))
                continue;

            bool match = want ? name_equal(name, want) : (logical_index == wanted_entry);
            if (match) {
                u32 child_cluster = ((u32)rd16(e + 20) << 16) | rd16(e + 26);
                u32 child_size = rd32(e + 28);
                u32 child_ino;
                int rc = node_alloc(fs, child_cluster, child_size, e[11],
                                    inode->ino, slot_index, entry_lfn_count,
                                    &child_ino);
                if (rc != VFS_OK) return rc;
                if (found_ino) *found_ino = child_ino;
                if (found_name && cap) {
                    kstrncpy(found_name, name, cap - 1);
                    found_name[cap - 1] = 0;
                }
                return VFS_OK;
            }
            logical_index++;
        }

        u32 next = fat_read(fs, cluster);
        if (next >= FAT32_EOC) break;
        if (next < 2 || next > fs->max_cluster || next == FAT32_BAD)
            return VFS_ERR_IO;
        cluster = next;
    }
    return VFS_ERR_NOTFOUND;
}

static int fat32_find(struct vfs_inode *inode, const char *name, size_t *inode_out) {
    u32 ino = 0;
    int rc;
    if (!inode_out) return VFS_ERR_INVAL;
    rc = scan_dir_for(inode, name, 0, &ino, NULL, 0);
    if (rc == VFS_OK) *inode_out = ino;
    return rc;
}

static int fat32_readdir(struct vfs_inode *inode, size_t entry,
                         char *name, size_t *inode_out) {
    u32 ino = 0;
    int rc;
    if (!name || !inode_out) return VFS_ERR_INVAL;
    rc = scan_dir_for(inode, NULL, entry, &ino, name, VFS_MAX_NAME);
    if (rc == VFS_OK) *inode_out = ino;
    return rc;
}

static int fat32_update_dirent(struct fat32_fs *fs, struct fat32_node *node);

static int fat32_get_file_cluster(struct fat32_fs *fs, struct fat32_node *node,
                                  u32 index, bool allocate, u32 *out) {
    if (!fs || !node || !out) return VFS_ERR_INVAL;
    if (node->cluster < 2) {
        if (!allocate) return VFS_ERR_NOTFOUND;
        u32 fresh;
        int rc = alloc_cluster(fs, &fresh);
        if (rc != VFS_OK) return rc;
        node->cluster = fresh;
        rc = fat32_update_dirent(fs, node);
        if (rc != VFS_OK) {
            node->cluster = 0;
            (void)free_chain(fs, fresh);
            return rc;
        }
    }

    u32 cluster = node->cluster;
    for (u32 i = 0; i < index; ++i) {
        u32 next = fat_read(fs, cluster);
        if (next >= FAT32_EOC) {
            if (!allocate) return VFS_ERR_NOTFOUND;
            u32 fresh;
            int rc = alloc_cluster(fs, &fresh);
            if (rc != VFS_OK) return rc;
            rc = fat_write(fs, cluster, fresh);
            if (rc != VFS_OK) {
                (void)fat_write(fs, fresh, 0);
                return rc;
            }
            next = fresh;
        }
        if (next < 2 || next > fs->max_cluster || next == FAT32_BAD)
            return VFS_ERR_IO;
        cluster = next;
    }
    *out = cluster;
    return VFS_OK;
}

static int fat32_write_bytes(struct fat32_fs *fs, struct fat32_node *node,
                             u32 offset, const u8 *src, size_t size,
                             bool zero_fill) {
    size_t done = 0;
    u32 cb = cluster_bytes(fs);
    while (done < size) {
        u32 pos = offset + (u32)done;
        u32 index = pos / cb;
        u32 within = pos % cb;
        u32 cluster;
        int rc = fat32_get_file_cluster(fs, node, index, true, &cluster);
        if (rc != VFS_OK) return done ? (int)done : rc;
        if (read_cluster(fs, cluster) != VFS_OK)
            return done ? (int)done : VFS_ERR_IO;
        size_t take = cb - within;
        if (take > size - done) take = size - done;
        if (zero_fill) kmemset(fs->cluster_buf + within, 0, take);
        else kmemcpy(fs->cluster_buf + within, src + done, take);
        if (write_cluster(fs, cluster) != VFS_OK)
            return done ? (int)done : VFS_ERR_IO;
        done += take;
    }
    return (int)done;
}

static int fat32_update_dirent(struct fat32_fs *fs, struct fat32_node *node) {
    if (!fs || !node || !node->parent) return VFS_ERR_INVAL;
    struct fat32_node *parent = node_get(fs, node->parent);
    if (!parent || !(parent->attr & FAT32_ATTR_DIRECTORY)) return VFS_ERR_IO;
    u32 cluster, offset;
    int rc = dir_slot_locate(fs, parent->cluster, node->dir_slot, false,
                             &cluster, &offset);
    if (rc != VFS_OK) return rc;
    if (read_cluster(fs, cluster) != VFS_OK) return VFS_ERR_IO;
    u8 *e = fs->cluster_buf + offset;
    if (e[0] == 0x00 || e[0] == 0xE5 || e[11] == FAT32_ATTR_LFN)
        return VFS_ERR_IO;
    wr16(e + 20, (u16)(node->cluster >> 16));
    wr16(e + 26, (u16)node->cluster);
    wr32(e + 28, node->size);
    return write_cluster(fs, cluster);
}

static int fat32_file_read(struct vfs_inode *inode, void *buf,
                           size_t size, size_t offset) {
    if (!inode || !inode->mount || (!buf && size)) return VFS_ERR_INVAL;
    struct fat32_fs *fs = (struct fat32_fs*)inode->mount->data;
    struct fat32_node *node = node_get(fs, inode->ino);
    if (!node || (node->attr & FAT32_ATTR_DIRECTORY)) return VFS_ERR_ISDIR;
    if ((u64)offset >= inode->size || !size) return 0;
    if ((u64)offset + size > inode->size) size = (size_t)(inode->size - offset);
    if (node->cluster < 2) return VFS_ERR_IO;

    size_t done = 0;
    u32 cb = cluster_bytes(fs);
    u32 index = (u32)(offset / cb);
    u32 within = (u32)(offset % cb);
    u32 cluster;
    int rc = fat32_get_file_cluster(fs, node, index, false, &cluster);
    if (rc != VFS_OK) return VFS_ERR_IO;

    while (done < size) {
        if (read_cluster(fs, cluster) != VFS_OK)
            return done ? (int)done : VFS_ERR_IO;
        size_t take = cb - within;
        if (take > size - done) take = size - done;
        kmemcpy((u8*)buf + done, fs->cluster_buf + within, take);
        done += take;
        within = 0;
        if (done < size) {
            u32 next = fat_read(fs, cluster);
            if (next < 2 || next > fs->max_cluster || next == FAT32_BAD || next >= FAT32_EOC)
                return (int)done;
            cluster = next;
        }
    }
    return (int)done;
}

static int fat32_file_write(struct vfs_inode *inode, const void *buf,
                            size_t size, size_t offset) {
    if (!inode || !inode->mount || (!buf && size)) return VFS_ERR_INVAL;
    struct fat32_fs *fs = (struct fat32_fs*)inode->mount->data;
    struct fat32_node *node = node_get(fs, inode->ino);
    if (!node || (node->attr & FAT32_ATTR_DIRECTORY)) return VFS_ERR_ISDIR;
    if (!fs->writable) return VFS_ERR_READONLY;
    if (node->attr & FAT32_ATTR_READ_ONLY) return VFS_ERR_PERM;
    if ((u64)offset > VFS_MAX_FILE_SIZE || size > VFS_MAX_FILE_SIZE - offset)
        return VFS_ERR_FULL;
    if (!size) return 0;

    /* FAT32 has no sparse-file primitive: materialize the hole as zeroes. */
    if (offset > node->size) {
        u32 old_size = node->size;
        int zr = fat32_write_bytes(fs, node, old_size, NULL,
                                   offset - old_size, true);
        if (zr > 0) {
            node->size = old_size + (u32)zr;
            int mr = fat32_update_dirent(fs, node);
            inode->size = node->size;
            if (mr != VFS_OK) return mr;
        }
        if (zr < 0) return zr;
        if ((u32)zr != offset - old_size) return VFS_ERR_IO;
    }

    int wr = fat32_write_bytes(fs, node, (u32)offset, (const u8*)buf, size, false);
    if (wr > 0) {
        u64 end = (u64)offset + (u32)wr;
        if (end > node->size) node->size = (u32)end;
        int mr = fat32_update_dirent(fs, node);
        inode->size = node->size;
        if (mr != VFS_OK) return mr;
    }
    return wr;
}

static int fat32_dir_is_empty(struct fat32_fs *fs, struct fat32_node *dir) {
    if (!fs || !dir || !(dir->attr & FAT32_ATTR_DIRECTORY)) return 0;
    u32 cluster = dir->cluster;
    u32 guard = 0;
    while (cluster >= 2 && cluster <= fs->max_cluster &&
           guard++ < fs->total_clusters + 1u) {
        if (read_cluster(fs, cluster) != VFS_OK) return 0;
        u32 bytes = cluster_bytes(fs);
        for (u32 off = 0; off + 32u <= bytes; off += 32u) {
            const u8 *e = fs->cluster_buf + off;
            if (e[0] == 0x00) return 1;
            if (e[0] == 0xE5 || e[11] == FAT32_ATTR_LFN ||
                (e[11] & FAT32_ATTR_VOLUME_ID)) continue;
            if (e[0] == '.' && (e[1] == ' ' || e[1] == '.')) continue;
            return 0;
        }
        u32 next = fat_read(fs, cluster);
        if (next >= FAT32_EOC) return 1;
        if (next < 2 || next > fs->max_cluster || next == FAT32_BAD) return 0;
        cluster = next;
    }
    return 0;
}

static int fat32_dir_find_free_run(struct fat32_fs *fs, u32 dir_cluster,
                                   u32 needed, u32 *start_out,
                                   bool *needs_end_marker) {
    u32 cluster = dir_cluster;
    u32 slot = 0;
    u32 run_start = 0;
    u32 run_len = 0;
    u32 guard = 0;
    while (cluster >= 2 && cluster <= fs->max_cluster &&
           guard++ < fs->total_clusters + 1u) {
        if (read_cluster(fs, cluster) != VFS_OK) return VFS_ERR_IO;
        u32 bytes = cluster_bytes(fs);
        for (u32 off = 0; off + 32u <= bytes; off += 32u, ++slot) {
            const u8 *e = fs->cluster_buf + off;
            if (e[0] == 0x00) {
                *start_out = slot;
                *needs_end_marker = true;
                return VFS_OK;
            }
            if (e[0] == 0xE5) {
                if (!run_len) run_start = slot;
                run_len++;
                if (run_len >= needed) {
                    *start_out = run_start;
                    *needs_end_marker = false;
                    return VFS_OK;
                }
            } else {
                run_len = 0;
            }
        }
        u32 next = fat_read(fs, cluster);
        if (next >= FAT32_EOC) break;
        if (next < 2 || next > fs->max_cluster || next == FAT32_BAD)
            return VFS_ERR_IO;
        cluster = next;
    }
    *start_out = slot;
    *needs_end_marker = true;
    return VFS_OK;
}


static int fat32_short_alias_exists(struct fat32_fs *fs, u32 dir_cluster,
                                    const u8 alias[11]) {
    u32 cluster = dir_cluster, guard = 0;
    while (cluster >= 2 && cluster <= fs->max_cluster &&
           guard++ < fs->total_clusters + 1u) {
        if (read_cluster(fs, cluster) != VFS_OK) return -1;
        for (u32 off = 0; off + 32u <= cluster_bytes(fs); off += 32u) {
            u8 *e = fs->cluster_buf + off;
            if (e[0] == 0x00) return 0;
            if (e[0] == 0xE5 || e[11] == FAT32_ATTR_LFN ||
                (e[11] & FAT32_ATTR_VOLUME_ID)) continue;
            if (kmemcmp(e, alias, 11) == 0) return 1;
        }
        u32 next = fat_read(fs, cluster);
        if (next >= FAT32_EOC) return 0;
        if (next < 2 || next > fs->max_cluster || next == FAT32_BAD) return -1;
        cluster = next;
    }
    return 0;
}

static int fat32_dir_add_entry(struct fat32_fs *fs, struct fat32_node *parent,
                               const char *name, u8 attr, u32 first_cluster,
                               u32 file_size, u32 *slot_out, u8 *lfn_count_out) {
    if (!fs || !parent || !name || !fs->writable ||
        !(parent->attr & FAT32_ATTR_DIRECTORY)) return VFS_ERR_INVAL;
    u32 name_len = (u32)kstrlen(name);
    if (!name_len || name_len >= VFS_MAX_NAME || name_len > 63 ||
        kstrchr(name, '/') || kstrcmp(name, ".") == 0 || kstrcmp(name, "..") == 0)
        return VFS_ERR_INVAL;

    /* Reject names that FAT/VFAT cannot represent safely in this ASCII VFS. */
    for (u32 i = 0; i < name_len; ++i) {
        u8 c = (u8)name[i];
        if (c < 0x20 || c >= 0x7F || c == '\\' || c == ':' || c == '*' ||
            c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
            return VFS_ERR_INVAL;
    }

    u8 alias[11];
    bool needs_lfn = false;
    u8 nt_case = 0;
    u32 base_end = name_len;
    u32 dot = 0xFFFFFFFFu;
    for (u32 i = 0; i < name_len; ++i) if (name[i] == '.') {
        if (dot != 0xFFFFFFFFu) return VFS_ERR_INVAL;
        dot = i;
    }
    if (dot != 0xFFFFFFFFu) base_end = dot;
    u32 ext_start = (dot == 0xFFFFFFFFu) ? name_len : dot + 1u;
    u32 ext_len = name_len - ext_start;
    if (!base_end || base_end > 8 || ext_len > 3) needs_lfn = true;

    bool base_lower = false, base_upper = false;
    bool ext_lower = false, ext_upper = false;
    for (u32 i = 0; i < name_len; ++i) {
        if (i == dot) continue;
        char c = name[i];
        bool base = i < base_end;
        if (c >= 'a' && c <= 'z') { if (base) base_lower = true; else ext_lower = true; }
        else if (c >= 'A' && c <= 'Z') { if (base) base_upper = true; else ext_upper = true; }
        else if (!((c >= '0' && c <= '9') || c == '_' || c == '-' || c == '$' || c == '~'))
            needs_lfn = true;
    }
    if ((base_lower && base_upper) || (ext_lower && ext_upper)) needs_lfn = true;
    if (base_lower) nt_case |= 0x08u;
    if (ext_lower) nt_case |= 0x10u;

    if (!needs_lfn) {
        kmemset(alias, ' ', sizeof(alias));
        for (u32 i = 0; i < base_end; ++i) {
            char c = name[i];
            if (c >= 'a' && c <= 'z') c -= 32;
            alias[i] = (u8)c;
        }
        for (u32 i = 0; i < ext_len; ++i) {
            char c = name[ext_start + i];
            if (c >= 'a' && c <= 'z') c -= 32;
            alias[8 + i] = (u8)c;
        }
    } else {
        char clean[9];
        u32 clean_len = 0;
        for (u32 i = 0; i < base_end && clean_len < 8; ++i) {
            char c = name[i];
            if (c == ' ' || c == '.') continue;
            if (c >= 'a' && c <= 'z') c -= 32;
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '_' || c == '$' || c == '~' || c == '-')) c = '_';
            clean[clean_len++] = c;
        }
        if (!clean_len) clean[clean_len++] = 'F';
        clean[clean_len] = 0;
        kmemset(alias, ' ', sizeof(alias));
        for (u32 i = 0; i < ext_len && i < 3; ++i) {
            char c = name[ext_start + i];
            if (c >= 'a' && c <= 'z') c -= 32;
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) c = '_';
            alias[8 + i] = (u8)c;
        }

        bool unique = false;
        for (u32 suffix = 1; suffix < 100000u; ++suffix) {
            char tail[8];
            u32 tn = 0;
            u32 x = suffix;
            char digits[6]; u32 dn = 0;
            do { digits[dn++] = (char)('0' + (x % 10u)); x /= 10u; } while (x && dn < sizeof(digits));
            tail[tn++] = '~';
            while (dn) tail[tn++] = digits[--dn];
            if (tn > 7) continue;
            kmemset(alias, ' ', 8);
            u32 prefix = 8u - tn;
            if (prefix > clean_len) prefix = clean_len;
            kmemcpy(alias, clean, prefix);
            kmemcpy(alias + prefix, tail, tn);

            int collision = fat32_short_alias_exists(fs, parent->cluster, alias);
            if (collision < 0) return VFS_ERR_IO;
            if (!collision) { unique = true; break; }
        }
        if (!unique) return VFS_ERR_FULL;
    }

    /* Short aliases share the same namespace as ordinary 8.3 names. */
    {
        int exists = fat32_short_alias_exists(fs, parent->cluster, alias);
        if (exists < 0) return VFS_ERR_IO;
        if (exists) return VFS_ERR_EXISTS;
    }

    u8 lfn_count = needs_lfn ? (u8)((name_len + 12u) / 13u) : 0;
    u32 needed = (u32)lfn_count + 1u;
    u8 records[6][32];
    kmemset(records, 0, sizeof(records));

    if (lfn_count) {
        u8 sum = short_checksum(alias);
        for (u32 i = 0; i < lfn_count; ++i) {
            u32 ordinal = (u32)lfn_count - i;
            u8 *e = records[i];
            e[0] = (u8)(ordinal | (ordinal == lfn_count ? 0x40u : 0u));
            e[11] = FAT32_ATTR_LFN;
            e[12] = 0;
            e[13] = sum;
            wr16(e + 26, 0);
            const u32 offsets[13] = { 1,3,5,7,9,14,16,18,20,22,24,28,30 };
            for (u32 j = 0; j < 13; ++j) {
                u32 pos = (ordinal - 1u) * 13u + j;
                u16 ch;
                if (pos < name_len) ch = (u8)name[pos];
                else if (pos == name_len && (name_len % 13u) != 0) ch = 0;
                else ch = 0xFFFFu;
                wr16(e + offsets[j], ch);
            }
        }
    }

    u8 *short_e = records[lfn_count];
    kmemcpy(short_e, alias, 11);
    short_e[11] = attr;
    short_e[12] = needs_lfn ? 0 : nt_case;
    wr16(short_e + 20, (u16)(first_cluster >> 16));
    wr16(short_e + 26, (u16)first_cluster);
    wr32(short_e + 28, file_size);

    u32 start_slot = 0;
    bool marker = false;
    int rc = fat32_dir_find_free_run(fs, parent->cluster, needed,
                                     &start_slot, &marker);
    if (rc != VFS_OK) return rc;

    u32 written = 0;
    for (; written < needed; ++written) {
        rc = dir_write_slot(fs, parent->cluster, start_slot + written,
                            records[written], true);
        if (rc != VFS_OK) break;
    }
    if (rc == VFS_OK && marker) {
        u8 zero[32]; kmemset(zero, 0, sizeof(zero));
        rc = dir_write_slot(fs, parent->cluster, start_slot + needed,
                            zero, true);
    }
    if (rc != VFS_OK) {
        for (u32 i = 0; i < written; ++i) {
            u8 dead[32];
            if (dir_read_slot(fs, parent->cluster, start_slot + i, dead) == VFS_OK) {
                dead[0] = 0xE5;
                (void)dir_write_slot(fs, parent->cluster, start_slot + i, dead, false);
            }
        }
        return rc;
    }
    if (slot_out) *slot_out = start_slot + lfn_count;
    if (lfn_count_out) *lfn_count_out = lfn_count;
    return VFS_OK;
}

static int fat32_create_common(struct vfs_inode *parent_inode, const char *name,
                               u32 mode, bool is_dir,
                               struct vfs_inode **created) {
    (void)mode;
    if (!parent_inode || !created || !parent_inode->mount) return VFS_ERR_INVAL;
    struct fat32_fs *fs = (struct fat32_fs*)parent_inode->mount->data;
    struct fat32_node *parent = node_get(fs, parent_inode->ino);
    if (!fs || !fs->writable) return VFS_ERR_READONLY;
    if (!parent || !(parent->attr & FAT32_ATTR_DIRECTORY)) return VFS_ERR_NOTDIR;
    *created = NULL;

    /* Use the VFS lookup path so case-insensitive LFN duplicates are rejected. */
    size_t existing;
    if (parent_inode->ops && parent_inode->ops->find &&
        parent_inode->ops->find(parent_inode, name, &existing) == VFS_OK)
        return VFS_ERR_EXISTS;

    u32 child_cluster = 0;
    if (is_dir) {
        int rc = alloc_cluster(fs, &child_cluster);
        if (rc != VFS_OK) return rc;
        if (read_cluster(fs, child_cluster) != VFS_OK) {
            (void)free_chain(fs, child_cluster);
            return VFS_ERR_IO;
        }
        kmemset(fs->cluster_buf, 0, cluster_bytes(fs));
        /* FAT short entries for . and .. */
        kmemset(fs->cluster_buf, ' ', 11);
        fs->cluster_buf[0] = '.';
        fs->cluster_buf[11] = FAT32_ATTR_DIRECTORY;
        wr16(fs->cluster_buf + 20, (u16)(child_cluster >> 16));
        wr16(fs->cluster_buf + 26, (u16)child_cluster);
        kmemset(fs->cluster_buf + 32, ' ', 11);
        fs->cluster_buf[32] = '.';
        fs->cluster_buf[33] = '.';
        fs->cluster_buf[43] = FAT32_ATTR_DIRECTORY;
        wr16(fs->cluster_buf + 52, (u16)(parent->cluster >> 16));
        wr16(fs->cluster_buf + 58, (u16)parent->cluster);
        if (write_cluster(fs, child_cluster) != VFS_OK) {
            (void)free_chain(fs, child_cluster);
            return VFS_ERR_IO;
        }
    }

    u8 attr = is_dir ? FAT32_ATTR_DIRECTORY : FAT32_ATTR_ARCHIVE;
    u32 slot;
    u8 lfn_count;
    int rc = fat32_dir_add_entry(fs, parent, name, attr, child_cluster,
                                 0, &slot, &lfn_count);
    if (rc != VFS_OK) {
        if (child_cluster) (void)free_chain(fs, child_cluster);
        return rc;
    }

    u32 ino;
    rc = node_alloc(fs, child_cluster, 0, attr, parent_inode->ino,
                    slot, lfn_count, &ino);
    if (rc != VFS_OK) {
        /* Best-effort rollback: mark the new short and LFN records deleted. */
        for (u32 i = 0; i <= lfn_count; ++i) {
            u8 e[32];
            if (dir_read_slot(fs, parent->cluster, slot - lfn_count + i, e) == VFS_OK) {
                e[0] = 0xE5;
                (void)dir_write_slot(fs, parent->cluster, slot - lfn_count + i, e, false);
            }
        }
        if (child_cluster) (void)free_chain(fs, child_cluster);
        return rc;
    }
    rc = fat32_load_inode(parent_inode->mount, ino, created);
    if (rc != VFS_OK) {
        for (u32 i = 0; i <= lfn_count; ++i) {
            u8 e[32];
            if (dir_read_slot(fs, parent->cluster, slot - lfn_count + i, e) == VFS_OK) {
                e[0] = 0xE5;
                (void)dir_write_slot(fs, parent->cluster, slot - lfn_count + i, e, false);
            }
        }
        if (child_cluster) (void)free_chain(fs, child_cluster);
        return rc;
    }
    (*created)->parent = parent_inode->ino;
    return VFS_OK;
}

static int fat32_create(struct vfs_inode *parent, const char *name, u32 mode,
                        struct vfs_inode **created) {
    return fat32_create_common(parent, name, mode, false, created);
}

static int fat32_mkdir(struct vfs_inode *parent, const char *name, u32 mode,
                       struct vfs_inode **created) {
    return fat32_create_common(parent, name, mode, true, created);
}

static int fat32_unlink(struct vfs_inode *parent_inode, const char *name,
                        struct vfs_inode *target_inode) {
    if (!parent_inode || !target_inode || !parent_inode->mount ||
        parent_inode->mount != target_inode->mount) return VFS_ERR_INVAL;
    struct fat32_fs *fs = (struct fat32_fs*)parent_inode->mount->data;
    struct fat32_node *parent = node_get(fs, parent_inode->ino);
    struct fat32_node *target = node_get(fs, target_inode->ino);
    if (!fs || !fs->writable) return VFS_ERR_READONLY;
    if (!parent || !target || !(parent->attr & FAT32_ATTR_DIRECTORY)) return VFS_ERR_NOTDIR;
    if ((target->attr & FAT32_ATTR_DIRECTORY) && !fat32_dir_is_empty(fs, target))
        return VFS_ERR_EXISTS;
    if (!(target->attr & FAT32_ATTR_DIRECTORY) && (target->attr & FAT32_ATTR_VOLUME_ID))
        return VFS_ERR_PERM;

    /* Delete all associated LFN records and the short-name record. */
    u32 first_slot = target->dir_slot - target->lfn_count;
    for (u32 i = 0; i <= target->lfn_count; ++i) {
        u8 e[32];
        int rc = dir_read_slot(fs, parent->cluster, first_slot + i, e);
        if (rc != VFS_OK) return rc;
        if (e[0] == 0x00) return VFS_ERR_IO;
        e[0] = 0xE5;
        rc = dir_write_slot(fs, parent->cluster, first_slot + i, e, false);
        if (rc != VFS_OK) return rc;
    }
    if (target->cluster >= 2) {
        int rc = free_chain(fs, target->cluster);
        if (rc != VFS_OK) return rc;
    }
    target->used = false;
    (void)name;
    return VFS_OK;
}

static int fat32_truncate(struct vfs_inode *inode) {
    if (!inode || !inode->mount) return VFS_ERR_INVAL;
    struct fat32_fs *fs = (struct fat32_fs*)inode->mount->data;
    struct fat32_node *node = node_get(fs, inode->ino);
    if (!fs || !node || (node->attr & FAT32_ATTR_DIRECTORY) ||
        (node->attr & FAT32_ATTR_VOLUME_ID)) return VFS_ERR_INVAL;
    if (!fs->writable) return VFS_ERR_READONLY;
    if (node->attr & FAT32_ATTR_READ_ONLY) return VFS_ERR_PERM;
    u32 old_cluster = node->cluster;
    u32 old_size = node->size;
    node->cluster = 0;
    node->size = 0;
    int rc = fat32_update_dirent(fs, node);
    if (rc != VFS_OK) {
        node->cluster = old_cluster;
        node->size = old_size;
        return rc;
    }
    inode->size = 0;
    /* A failure here leaks clusters but cannot leave a live dirent pointing
     * at clusters that have already been returned to the allocator. */
    return old_cluster >= 2 ? free_chain(fs, old_cluster) : VFS_OK;
}

static struct vfs_inode_ops fat32_dir_ops = {
    .read = NULL,
    .write = NULL,
    .readdir = fat32_readdir,
    .find = fat32_find
};

static struct vfs_inode_ops fat32_file_ops = {
    .read = fat32_file_read,
    .write = fat32_file_write,
    .readdir = NULL,
    .find = NULL
};

int fat32_load_inode(struct vfs_mount *mount, u32 ino, struct vfs_inode **out) {
    if (!mount || !mount->data || !out) return VFS_ERR_INVAL;
    struct fat32_fs *fs = (struct fat32_fs*)mount->data;
    struct fat32_node *n = node_get(fs, ino);
    if (!n) return VFS_ERR_NOTFOUND;
    struct vfs_inode *v = (struct vfs_inode*)kmalloc(sizeof(*v));
    if (!v) return VFS_ERR_NOMEM;
    kmemset(v, 0, sizeof(*v));
    v->ino = ino;
    v->size = n->size;
    v->uid = 0;
    v->gid = 0;
    v->parent = n->parent;
    if (n->attr & FAT32_ATTR_DIRECTORY)
        v->mode = VFS_TYPE_DIR | VFS_PERM_RWX_ALL;
    else if (n->attr & FAT32_ATTR_READ_ONLY)
        v->mode = VFS_TYPE_REG | VFS_PERM_R | VFS_PERM_GR | VFS_PERM_OR;
    else
        v->mode = VFS_TYPE_REG | VFS_PERM_R | VFS_PERM_W |
                  VFS_PERM_GR | VFS_PERM_GW | VFS_PERM_OR | VFS_PERM_OW;
    v->data = n;
    v->mount = mount;
    v->ops = VFS_IS_DIR(v->mode) ? &fat32_dir_ops : &fat32_file_ops;
    *out = v;
    return VFS_OK;
}

int fat32_mount(struct vfs_mount *mount) {
    if (!mount || !mount->block_dev || mount->block_dev->sector_size != 512 ||
        mount->block_dev->sector_count == 0) return VFS_ERR_NOTSUP;

    struct fat32_fs *fs = (struct fat32_fs*)kmalloc(sizeof(*fs));
    if (!fs) return VFS_ERR_NOMEM;
    kmemset(fs, 0, sizeof(*fs));
    fs->bdev = mount->block_dev;
    fs->sector_buf = (u8*)kmalloc(512);
    if (!fs->sector_buf) { kfree(fs); return VFS_ERR_NOMEM; }

    if (read_sectors(fs, 0, 1, fs->sector_buf) != VFS_OK) goto io_fail;
    if (fs->sector_buf[510] != 0x55 || fs->sector_buf[511] != 0xAA) goto invalid_fail;

    fs->bytes_per_sector = rd16(fs->sector_buf + 11);
    fs->sectors_per_cluster = fs->sector_buf[13];
    fs->reserved_sectors = rd16(fs->sector_buf + 14);
    fs->fats = fs->sector_buf[16];
    u32 root_entries = rd16(fs->sector_buf + 17);
    u32 total16 = rd16(fs->sector_buf + 19);
    u32 fat16 = rd16(fs->sector_buf + 22);
    u32 total32 = rd32(fs->sector_buf + 32);
    u32 fat32 = rd32(fs->sector_buf + 36);
    fs->ext_flags = rd16(fs->sector_buf + 40);
    fs->root_cluster = rd32(fs->sector_buf + 44) & FAT32_MASK;
    fs->fsinfo_sector = rd16(fs->sector_buf + 48);
    fs->total_sectors = total16 ? total16 : total32;

    if (fs->bytes_per_sector != 512 || !is_power_of_two(fs->sectors_per_cluster) ||
        fs->sectors_per_cluster > 128 || !fs->reserved_sectors ||
        fs->fats == 0 || fs->fats > 4 || root_entries != 0 || fat16 != 0 ||
        !fat32 || !fs->total_sectors ||
        fs->total_sectors > fs->bdev->sector_count)
        goto invalid_fail;

    fs->fat_size = fat32;
    fs->mirrored_fats = (fs->ext_flags & 0x0080u) == 0;
    fs->active_fat = fs->mirrored_fats ? 0u : (fs->ext_flags & 0x000Fu);
    if (fs->active_fat >= fs->fats) goto invalid_fail;

    /* Do all BPB geometry arithmetic wide before narrowing to an LBA. */
    u64 fat_region_sectors = (u64)fs->fats * fs->fat_size;
    u64 data_lba64 = (u64)fs->reserved_sectors + fat_region_sectors;
    if (data_lba64 >= fs->total_sectors || data_lba64 > 0xFFFFFFFFu ||
        fat_region_sectors > fs->total_sectors - fs->reserved_sectors)
        goto invalid_fail;
    fs->data_lba = (u32)data_lba64;
    fs->fat_lba = fat_copy_lba(fs, fs->active_fat);

    fs->total_clusters = (fs->total_sectors - fs->data_lba) /
                         fs->sectors_per_cluster;
    /* A FAT32 volume has at least 65,525 data clusters. */
    if (fs->total_clusters < 65525u || fs->total_clusters >= 0xFFFFFFu)
        goto invalid_fail;
    fs->max_cluster = fs->total_clusters + 1u;
    if (((u64)fs->fat_size * fs->bytes_per_sector) / 4u <= fs->max_cluster ||
        fs->root_cluster < 2 || fs->root_cluster > fs->max_cluster)
        goto invalid_fail;

    if (cluster_bytes(fs) > FAT32_MAX_CLUSTER_SIZE) goto invalid_fail;
    fs->cluster_buf = (u8*)kmalloc(cluster_bytes(fs));
    if (!fs->cluster_buf) goto nomem_fail;

    fs->writable = !(fs->bdev->flags & BLOCK_FLAG_READONLY) &&
                   fs->bdev->ops && fs->bdev->ops->write;

    fs->free_clusters = FAT32_FSINFO_UNKNOWN;
    fs->next_free = 2;
    if (fs->fsinfo_sector != 0xFFFFu && fs->fsinfo_sector < fs->reserved_sectors &&
        read_sectors(fs, fs->fsinfo_sector, 1, fs->sector_buf) == VFS_OK &&
        rd32(fs->sector_buf) == 0x41615252u &&
        rd32(fs->sector_buf + 484) == 0x61417272u &&
        rd32(fs->sector_buf + 508) == 0xAA550000u) {
        u32 free_count = rd32(fs->sector_buf + 488);
        u32 next_free = rd32(fs->sector_buf + 492);
        if (free_count <= fs->total_clusters) fs->free_clusters = free_count;
        if (next_free >= 2 && next_free <= fs->max_cluster) fs->next_free = next_free;
    }

    u32 root_ino;
    if (node_alloc(fs, fs->root_cluster, 0, FAT32_ATTR_DIRECTORY,
                   0, 0, 0, &root_ino) != VFS_OK || root_ino != 1)
        goto nomem_fail;

    mount->data = fs;
    mount->read_only = !fs->writable;
    vga_puts("[FAT32] mounted ", ATTR_DEFAULT);
    vga_puts(fs->bdev->name, ATTR_DEFAULT);
    vga_puts(fs->writable ? " (read-write)" : " (read-only)", ATTR_DEFAULT);
    vga_putln("", ATTR_DEFAULT);
    return VFS_OK;

io_fail:
    kfree(fs->sector_buf); kfree(fs); return VFS_ERR_IO;
invalid_fail:
    kfree(fs->sector_buf); kfree(fs); return VFS_ERR_NOTSUP;
nomem_fail:
    if (fs->cluster_buf) kfree(fs->cluster_buf);
    if (fs->sector_buf) kfree(fs->sector_buf);
    kfree(fs);
    return VFS_ERR_NOMEM;
}

int fat32_unmount(struct vfs_mount *mount) {
    struct fat32_fs *fs = mount ? (struct fat32_fs*)mount->data : NULL;
    if (fs) {
        if (fs->writable && fs->bdev && fs->bdev->ops && fs->bdev->ops->ioctl)
            (void)block_ioctl(fs->bdev, BLOCK_IOCTL_FLUSH, NULL);
        if (fs->cluster_buf) kfree(fs->cluster_buf);
        if (fs->sector_buf) kfree(fs->sector_buf);
        kfree(fs);
    }
    if (mount) mount->data = NULL;
    return VFS_OK;
}

int fat32_root(struct vfs_mount *mount, struct vfs_inode **inode) {
    return fat32_load_inode(mount, 1, inode);
}

struct vfs_fs_ops fat32_fs_ops = {
    .mount = fat32_mount,
    .unmount = fat32_unmount,
    .root = fat32_root,
    .load_inode = fat32_load_inode,
    .create = fat32_create,
    .mkdir = fat32_mkdir,
    .unlink = fat32_unlink,
    .truncate = fat32_truncate
};
