
#include "block.h"
#include "../../include/io.h"
#include "../../include/string.h"
#include "../../include/mm.h"
#include <vga.h>

static struct block_device devices[BLOCK_MAX_DEVICES];

int block_init(void) {
    kmemset(devices, 0, sizeof(devices));
    vga_putln("[BLOCK] Block device subsystem initialized", ATTR_DEFAULT);
    return 0;
}

int block_register(struct block_device *dev) {
    if (!dev || !dev->name[0] || !dev->ops || !dev->ops->read)
        return -1;

    if (dev->sector_size == 0)
        dev->sector_size = BLOCK_SECTOR_SIZE;

    if (block_get(dev->name))
        return -2;

    for (int i = 0; i < BLOCK_MAX_DEVICES; i++) {
        if (!devices[i].in_use) {
            kmemcpy(&devices[i], dev, sizeof(struct block_device));
            devices[i].in_use = true;
            vga_puts("[BLOCK] Registered device: ", ATTR_DEFAULT);
            vga_putln(devices[i].name, ATTR_DEFAULT);
            return 0;
        }
    }
    return -3;
}

int block_unregister(const char *name) {
    if (!name) return -1;
    for (int i = 0; i < BLOCK_MAX_DEVICES; i++) {
        if (devices[i].in_use && kstrcmp(devices[i].name, name) == 0) {
            kmemset(&devices[i], 0, sizeof(devices[i]));
            return 0;
        }
    }
    return -1;
}

struct block_device *block_get_by_index(int index) {
    if (index < 0 || index >= BLOCK_MAX_DEVICES)
        return NULL;
    if (!devices[index].in_use)
        return NULL;
    return &devices[index];
}

struct block_device *block_get(const char *name) {
    if (!name) return NULL;
    for (int i = 0; i < BLOCK_MAX_DEVICES; i++) {
        if (devices[i].in_use && kstrcmp(devices[i].name, name) == 0)
            return &devices[i];
    }
    return NULL;
}

int block_count(void) {
    int n = 0;
    for (int i = 0; i < BLOCK_MAX_DEVICES; i++)
        if (devices[i].in_use) n++;
    return n;
}

const char *block_name(const struct block_device *dev) {
    return dev ? dev->name : "";
}

int block_read_timeout(struct block_device *dev, u64 sector, u32 count, void *buffer, u32 timeout_ms) {
    if (!dev || !dev->in_use || !dev->ops || !dev->ops->read || !buffer || count == 0)
        return -1;
    if (sector >= dev->sector_count || (u64)count > dev->sector_count - sector)
        return -1;
    if (dev->ops->read_timed)
        return dev->ops->read_timed(dev->private, sector, count, buffer, timeout_ms);
    /* Legacy drivers are required to have a bounded read implementation. */
    return dev->ops->read(dev->private, sector, count, buffer);
}

int block_write_timeout(struct block_device *dev, u64 sector, u32 count, const void *buffer, u32 timeout_ms) {
    if (!dev || !dev->in_use || (dev->flags & BLOCK_FLAG_READONLY) ||
        !dev->ops || !dev->ops->write || !buffer || count == 0)
        return -1;
    if (sector >= dev->sector_count || (u64)count > dev->sector_count - sector)
        return -1;
    if (dev->ops->write_timed)
        return dev->ops->write_timed(dev->private, sector, count, buffer, timeout_ms);
    return dev->ops->write(dev->private, sector, count, buffer);
}

int block_read(struct block_device *dev, u64 sector, u32 count, void *buffer) {
    return block_read_timeout(dev, sector, count, buffer, BLOCK_DEFAULT_TIMEOUT_MS);
}

int block_write(struct block_device *dev, u64 sector, u32 count, const void *buffer) {
    return block_write_timeout(dev, sector, count, buffer, BLOCK_DEFAULT_TIMEOUT_MS);
}

int block_ioctl(struct block_device *dev, int cmd, void *arg) {
    if (!dev || !dev->in_use || !dev->ops || !dev->ops->ioctl)
        return -1;
    return dev->ops->ioctl(dev->private, cmd, arg);
}

static int ramdisk_read(void *priv, u64 sector, u32 count, void *buffer) {
    struct ramdisk_dev *rd = (struct ramdisk_dev*)priv;
    if (!rd || sector >= rd->size_sectors || (u64)count > rd->size_sectors - sector)
        return -1;
    kmemcpy(buffer,
            (u8*)rd->data + sector * BLOCK_SECTOR_SIZE,
            (usize)count * BLOCK_SECTOR_SIZE);
    return 0;
}

static int ramdisk_write(void *priv, u64 sector, u32 count, const void *buffer) {
    struct ramdisk_dev *rd = (struct ramdisk_dev*)priv;
    if (!rd || sector >= rd->size_sectors || (u64)count > rd->size_sectors - sector)
        return -1;
    kmemcpy((u8*)rd->data + sector * BLOCK_SECTOR_SIZE,
            buffer,
            (usize)count * BLOCK_SECTOR_SIZE);
    return 0;
}

static int ramdisk_read_timed(void *priv, u64 sector, u32 count, void *buffer, u32 timeout_ms) {
    (void)timeout_ms;
    return ramdisk_read(priv, sector, count, buffer);
}

static int ramdisk_write_timed(void *priv, u64 sector, u32 count, const void *buffer, u32 timeout_ms) {
    (void)timeout_ms;
    return ramdisk_write(priv, sector, count, buffer);
}

static struct block_dev_ops ramdisk_ops = {
    .read = ramdisk_read,
    .write = ramdisk_write,
    .ioctl = NULL,
    .read_timed = ramdisk_read_timed,
    .write_timed = ramdisk_write_timed,
};

int ramdisk_init(struct block_device *dev, u32 size_mb) {
    if (!dev || size_mb == 0) return -1;
    struct ramdisk_dev *rd = (struct ramdisk_dev*)kmalloc(sizeof(*rd));
    if (!rd) return -1;
    u64 bytes = (u64)size_mb * 1024ULL * 1024ULL;
    u8 *data = (u8*)kmalloc((usize)bytes);
    if (!data) { kfree(rd); return -1; }
    kmemset(data, 0, (usize)bytes);
    rd->data = data;
    rd->size_sectors = bytes / BLOCK_SECTOR_SIZE;
    dev->private = rd;
    dev->sector_count = rd->size_sectors;
    dev->sector_size = BLOCK_SECTOR_SIZE;
    dev->ops = &ramdisk_ops;
    dev->parent = NULL;
    dev->start_lba = 0;
    return 0;
}

void ramdisk_cleanup(struct block_device *dev) {
    if (!dev || !dev->private) return;
    struct ramdisk_dev *rd = (struct ramdisk_dev*)dev->private;
    if (rd->data) kfree(rd->data);
    kfree(rd);
    dev->private = NULL;
}
