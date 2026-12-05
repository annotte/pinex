#include "device_manager.h"
#include <partition.h>
#include <vfs.h>
#include <string.h>
#include <mm.h>
#include <vga.h>

static volatile int g_partition_scan_pending;
static int g_scan_in_progress;

static void copy_name(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = 0; return; }
    kstrncpy(dst, src, cap - 1);
    dst[cap - 1] = 0;
}

static int probe_ext2(struct block_device *dev) {
    if (!dev || dev->sector_size == 0 || dev->sector_count == 0) return 0;

    /* ext2 magic is at byte 1080 (superblock + 56). */
    const u64 magic_off = 1024 + 56;
    const u32 sec = dev->sector_size;
    const u32 first = (u32)(magic_off / sec);
    const u32 offset = (u32)(magic_off % sec);
    const u32 count = (offset + 2 <= sec) ? 1 : 2;
    if ((u64)first + count > dev->sector_count) return 0;

    u8 *buf = (u8*)kmalloc((usize)sec * count);
    if (!buf) return 0;
    int ok = block_read_timeout(dev, first, count, buf, 2000) == 0 &&
             buf[offset] == 0x53 && buf[offset + 1] == 0xEF;
    kfree(buf);
    return ok;
}

static u16 probe_le16(const u8 *p) {
    return (u16)p[0] | ((u16)p[1] << 8);
}

static u32 probe_le32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) |
           ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static int probe_fat32(struct block_device *dev) {
    if (!dev || dev->sector_size != 512 || dev->sector_count == 0) return 0;
    u8 *buf = (u8*)kmalloc(512);
    if (!buf) return 0;
    int ok = 0;
    if (block_read_timeout(dev, 0, 1, buf, 2000) == 0 &&
        buf[510] == 0x55 && buf[511] == 0xAA) {
        u32 bps = probe_le16(buf + 11);
        u32 spc = buf[13];
        u32 reserved = probe_le16(buf + 14);
        u32 fats = buf[16];
        u32 root_entries = probe_le16(buf + 17);
        u32 total16 = probe_le16(buf + 19);
        u32 fat16 = probe_le16(buf + 22);
        u32 total = total16 ? total16 : probe_le32(buf + 32);
        u32 fat_size = probe_le32(buf + 36);
        u32 root_cluster = probe_le32(buf + 44) & 0x0FFFFFFFu;
        u64 data_lba = (u64)reserved + (u64)fats * fat_size;

        ok = bps == 512 && spc && !(spc & (spc - 1)) && spc <= 128 &&
             reserved && fats >= 1 && fats <= 4 && root_entries == 0 &&
             fat16 == 0 && fat_size && total && data_lba < total &&
             total <= dev->sector_count;
        if (ok) {
            u32 clusters = (u32)((total - data_lba) / spc);
            u32 max_cluster = clusters + 1u;
            ok = clusters >= 65525u && clusters < 0xFFFFFFu &&
                 root_cluster >= 2 && root_cluster <= max_cluster &&
                 ((u64)fat_size * 512u / 4u) > max_cluster;
        }
    }
    kfree(buf);
    return ok;
}

static int probe_iso9660(struct block_device *dev) {
    if (!dev || dev->sector_size != 512 || dev->sector_count <= 16 * 4) return 0;
    u8 buf[2048];
    int ok = block_read_timeout(dev, 16 * 4, 4, buf, 2000) == 0 &&
             buf[0] == 1 && kstrncmp((const char*)buf + 1, "CD001", 5) == 0;
    return ok;
}

int device_manager_init(void) {
    g_partition_scan_pending = 0;
    g_scan_in_progress = 0;
    int r = block_init();
    if (r == 0)
        vga_putln("[DEV] Device manager initialized", ATTR_DEFAULT);
    return r;
}

int device_manager_register_block(struct block_device *dev) {
    return block_register(dev);
}

int device_manager_sync(void) {
    return vfs_sync_block_devices();
}

int device_manager_request_partition_scan(void) {
    g_partition_scan_pending = 1;
    return 0;
}

int device_manager_scan_pending(void) {
    return g_partition_scan_pending ? 1 : 0;
}

int device_manager_run_deferred_scan(void) {
    if (!g_partition_scan_pending) return 0;
    if (g_scan_in_progress) return -1;
    g_scan_in_progress = 1;
    g_partition_scan_pending = 0;

    int found = partition_scan_all();
    if (found < 0) found = 0;

    (void)device_manager_sync();
    g_scan_in_progress = 0;

    vga_puts("[DEV] Deferred partition scan complete: ", ATTR_DEFAULT);
    vga_put_u64((u64)found, ATTR_DEFAULT);
    vga_putln(" partition(s)", ATTR_DEFAULT);
    return found;
}

int device_manager_rescan(void) {
    g_partition_scan_pending = 1;
    return device_manager_run_deferred_scan();
}

struct block_device *device_manager_get(int index) {
    return block_get_by_index(index);
}

int device_manager_count(void) {
    return block_count();
}

struct block_device *device_manager_get_ordinal(int ordinal) {
    if (ordinal < 0) return NULL;
    int seen = 0;
    for (int i = 0; i < BLOCK_MAX_DEVICES; i++) {
        struct block_device *d = block_get_by_index(i);
        if (!d) continue;
        if (seen++ == ordinal) return d;
    }
    return NULL;
}

int device_manager_fill_info(struct block_device *dev, struct pinex_blkinfo *info) {
    if (!dev || !info) return -1;
    kmemset(info, 0, sizeof(*info));
    kstrncpy(info->name, dev->name, sizeof(info->name) - 1);
    info->name[sizeof(info->name) - 1] = 0;
    if (dev->parent) {
        kstrncpy(info->parent, dev->parent->name, sizeof(info->parent) - 1);
        info->parent[sizeof(info->parent) - 1] = 0;
    }
    info->start_lba = dev->start_lba;
    info->sector_count = dev->sector_count;
    info->sector_size = dev->sector_size;
    info->kind = dev->parent ? PINEX_DEVICE_KIND_PARTITION : PINEX_DEVICE_KIND_DISK;
    info->readonly = (dev->flags & BLOCK_FLAG_READONLY) ? 1u : 0u;
    /* Filesystems may occupy a whole disk (as in the default Pinex QEMU image)
     * or a partition. Probe both; the parent disk simply remains "disk" when
     * it contains only a partition table. */
    device_manager_detect_fs(dev, info->fstype, sizeof(info->fstype));
    return 0;
}

int device_manager_detect_fs(struct block_device *dev, char *name, size_t name_size) {
    if (!dev || !name || name_size == 0) return -1;
    name[0] = 0;
    if (probe_ext2(dev)) { copy_name(name, name_size, "ext2"); return DEVICE_FS_EXT2; }
    if (probe_fat32(dev)) { copy_name(name, name_size, "fat32"); return DEVICE_FS_FAT32; }
    if (probe_iso9660(dev)) { copy_name(name, name_size, "iso9660"); return DEVICE_FS_ISO9660; }
    return DEVICE_FS_UNKNOWN;
}

int device_manager_find_fs(const char *device_name, char *name, size_t name_size) {
    if (!device_name || !name || name_size == 0) return -1;
    struct block_device *d = block_get(device_name);
    if (!d) return -1;
    if (!d->parent) return DEVICE_FS_UNKNOWN;
    return device_manager_detect_fs(d, name, name_size);
}
