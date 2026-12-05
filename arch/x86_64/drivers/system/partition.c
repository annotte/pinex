
#include "partition.h"
#include "block.h"
#include <string.h>
#include <mm.h>
#include <vga.h>

#define PARTITION_MAX 128

struct partition_info {
    struct block_device dev;
    struct block_device *parent;
    u64 start_lba;
};

static struct partition_info parts[PARTITION_MAX];

static u32 le32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static u64 le64(const u8 *p) {
    return (u64)le32(p) | ((u64)le32(p + 4) << 32);
}

static int part_read(void *priv, u64 sector, u32 count, void *buffer) {
    struct partition_info *p = (struct partition_info*)priv;
    if (!p || !p->parent) return -1;
    return block_read_timeout(p->parent, p->start_lba + sector, count, buffer, 2000);
}

static int part_write(void *priv, u64 sector, u32 count, const void *buffer) {
    struct partition_info *p = (struct partition_info*)priv;
    if (!p || !p->parent) return -1;
    return block_write_timeout(p->parent, p->start_lba + sector, count, buffer, 2000);
}

static int part_ioctl(void *priv, int cmd, void *arg) {
    struct partition_info *p = (struct partition_info*)priv;
    if (!p || !p->parent) return -1;
    return block_ioctl(p->parent, cmd, arg);
}

static int alloc_partition(struct block_device *parent, u64 start, u64 count, int number) {
    if (!parent || !count || number <= 0) return -1;

    char name[32];
    kstrncpy(name, parent->name, sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    char *s = name;
    while (*s) s++;
    if ((usize)(s - name) + 12 >= sizeof(name)) return -1;

    if (number >= 10) {
        *s++ = (char)('0' + (number / 10));
        *s++ = (char)('0' + (number % 10));
    } else {
        *s++ = (char)('0' + number);
    }
    *s = '\0';

    if (block_get(name)) return 0;

    int slot = -1;
    for (int i = 0; i < PARTITION_MAX; i++) {
        if (!parts[i].dev.in_use) { slot = i; break; }
    }
    if (slot < 0) return -1;

    struct partition_info *p = &parts[slot];
    kmemset(p, 0, sizeof(*p));
    p->parent = parent;
    p->start_lba = start;
    kstrncpy(p->dev.name, name, sizeof(p->dev.name) - 1);
    p->dev.name[sizeof(p->dev.name) - 1] = '\0';
    p->dev.sector_count = count;
    p->dev.sector_size = parent->sector_size;
    p->dev.flags = (parent->flags & BLOCK_FLAG_READONLY) | BLOCK_FLAG_PARTITION;
    p->dev.private = p;
    p->dev.parent = parent;
    p->dev.start_lba = start;

    static struct block_dev_ops ops = {
        .read = part_read,
        .write = part_write,
        .ioctl = part_ioctl,
    };
    p->dev.ops = &ops;

    int r = block_register(&p->dev);
    if (r == 0) {
        vga_puts("[PART] ", ATTR_DEFAULT);
        vga_puts(p->dev.name, ATTR_DEFAULT);
        vga_puts(" start=", ATTR_DEFAULT);
        vga_put_u64(start, ATTR_DEFAULT);
        vga_puts(" sectors=", ATTR_DEFAULT);
        vga_put_u64(count, ATTR_DEFAULT);
        vga_putln("", ATTR_DEFAULT);
        p->dev.in_use = true;
    }
    return r;
}

static int scan_gpt(struct block_device *disk, const u8 *hdr) {
    if (kstrncmp((const char*)hdr, "EFI PART", 8) != 0) return 0;
    u32 header_size = le32(hdr + 12);
    if (header_size < 92 || header_size > disk->sector_size) return -1;

    u64 entries_lba = le64(hdr + 72);
    u32 entry_count = le32(hdr + 80);
    u32 entry_size = le32(hdr + 84);
    if (entry_count == 0 || entry_size < 128 || entry_size > 1024)
        return -1;
    if (entry_count > 128) entry_count = 128;
    if (entries_lba >= disk->sector_count) return -1;

    u8 *sector = (u8*)kmalloc(disk->sector_size);
    u8 *entry = (u8*)kmalloc(entry_size);
    if (!sector || !entry) {
        if (sector) kfree(sector);
        if (entry) kfree(entry);
        return -1;
    }

    int found = 0;
    u32 per_sector = disk->sector_size / entry_size;
    if (per_sector == 0) { kfree(sector); kfree(entry); return -1; }

    for (u32 i = 0; i < entry_count; i++) {
        u64 lba = entries_lba + (i / per_sector);
        u32 off = (i % per_sector) * entry_size;
        if (block_read_timeout(disk, lba, 1, sector, 2000) != 0) break;
        kmemcpy(entry, sector + off, entry_size);

        bool empty = true;
        for (int b = 0; b < 16; b++) if (entry[b]) { empty = false; break; }
        if (empty) continue;

        u64 first = le64(entry + 32);
        u64 last = le64(entry + 40);
        if (first == 0 || last < first || last >= disk->sector_count) continue;
        if (alloc_partition(disk, first, last - first + 1, (int)i + 1) == 0)
            found++;
    }

    kfree(sector); kfree(entry);
    return found;
}

static int scan_mbr(struct block_device *disk, const u8 *mbr) {
    int found = 0;
    for (int i = 0; i < 4; i++) {
        const u8 *e = mbr + 446 + i * 16;
        u8 type = e[4];
        u32 start = le32(e + 8);
        u32 count = le32(e + 12);
        if (!type || !count) continue;
        if (type == 0xEE) continue; /* protective GPT entry */
        if ((u64)start + count > disk->sector_count) continue;
        if (alloc_partition(disk, start, count, i + 1) == 0)
            found++;
    }
    return found;
}

int partition_scan_device(struct block_device *disk) {
    if (!disk || disk->parent) return 0;
    if (disk->sector_size < 512 || disk->sector_count < 1) return -1;

    u8 *sector = (u8*)kmalloc(disk->sector_size);
    if (!sector) return -1;

    int found = 0;
    if (block_read_timeout(disk, 1, 1, sector, 2000) == 0 && kstrncmp((const char*)sector, "EFI PART", 8) == 0) {
        found = scan_gpt(disk, sector);
    } else if (block_read_timeout(disk, 0, 1, sector, 2000) == 0) {
        if (sector[510] == 0x55 && sector[511] == 0xAA)
            found = scan_mbr(disk, sector);
    }

    kfree(sector);
    return found;
}

int partition_scan_all(void) {
    int total = 0;
    struct block_device *snapshot[BLOCK_MAX_DEVICES];
    int n = 0;
    for (int i = 0; i < BLOCK_MAX_DEVICES; i++) {
        struct block_device *d = block_get_by_index(i);
        if (d && !d->parent && n < BLOCK_MAX_DEVICES)
            snapshot[n++] = d;
    }
    for (int i = 0; i < n; i++) {
        int r = partition_scan_device(snapshot[i]);
        if (r > 0) total += r;
    }
    return total;
}
