
#include "block.h"
#include "../../include/io.h"
#include "../../include/string.h"
#include "../../include/mm.h"
#include "../video/vga.h"

static struct block_device devices[BLOCK_MAX_DEVICES];

void block_init(void) {
    kmemset(devices, 0, sizeof(devices));
    vga_putln("[BLOCK] Block device subsystem initialized", ATTR_OK);
}

int block_register(struct block_device *dev) {
    for (int i = 0; i < BLOCK_MAX_DEVICES; i++) {
        if (!devices[i].in_use) {
            kmemcpy(&devices[i], dev, sizeof(struct block_device));
            devices[i].in_use = true;
            vga_putln("[BLOCK] Registered device: ", ATTR_INFO);
            vga_putln(dev->name, ATTR_INFO);
            return 0;
        }
    }
    return -1;
}

int block_unregister(const char *name) {
    for (int i = 0; i < BLOCK_MAX_DEVICES; i++) {
        if (devices[i].in_use && kstrcmp(devices[i].name, name) == 0) {
            devices[i].in_use = false;
            return 0;
        }
    }
    return -1;
}

struct block_device *block_get(const char *name) {
    for (int i = 0; i < BLOCK_MAX_DEVICES; i++) {
        if (devices[i].in_use && kstrcmp(devices[i].name, name) == 0) {
            return &devices[i];
        }
    }
    return NULL;
}

int block_read(struct block_device *dev, u32 sector, u32 count, void *buffer) {
    if (!dev || !dev->in_use || !dev->ops || !dev->ops->read) {
        return -1;
    }
    
    if (sector + count > dev->sector_count) {
        return -1;
    }
    
    return dev->ops->read(dev->private, sector, count, buffer);
}

int block_write(struct block_device *dev, u32 sector, u32 count, const void *buffer) {
    if (!dev || !dev->in_use || !dev->ops || !dev->ops->write) {
        return -1;
    }
    
    if (sector + count > dev->sector_count) {
        return -1;
    }
    
    return dev->ops->write(dev->private, sector, count, buffer);
}

static int ramdisk_read(void *priv, u32 sector, u32 count, void *buffer) {
    struct ramdisk_dev *rd = (struct ramdisk_dev*)priv;

    if (sector + count > rd->size_sectors) {
        return -1;
    }

    kmemcpy(buffer, (u8*)rd->data + sector * BLOCK_SECTOR_SIZE, count * BLOCK_SECTOR_SIZE);
    return 0;
}

static int ramdisk_write(void *priv, u32 sector, u32 count, const void *buffer) {
    struct ramdisk_dev *rd = (struct ramdisk_dev*)priv;

    if (sector + count > rd->size_sectors) {
        return -1;
    }

    kmemcpy((u8*)rd->data + sector * BLOCK_SECTOR_SIZE, buffer, count * BLOCK_SECTOR_SIZE);
    return 0;
}

static struct block_dev_ops ramdisk_ops = {
    .read = ramdisk_read,
    .write = ramdisk_write,
    .ioctl = NULL,
};

int ramdisk_init(struct block_device *dev, u32 size_mb) {
    struct ramdisk_dev *rd = (struct ramdisk_dev*)kmalloc(sizeof(struct ramdisk_dev));
    if (!rd) {
        return -1;
    }

    u8 *data = (u8*)kmalloc(size_mb * 1024 * 1024);
    if (!data) {
        kfree(rd);
        return -1;
    }

    kmemset(rd, 0, sizeof(struct ramdisk_dev));
    kmemset(data, 0, size_mb * 1024 * 1024);
    
    rd->data = data;
    rd->size_sectors = (size_mb * 1024 * 1024) / BLOCK_SECTOR_SIZE;
    
    dev->private = rd;
    dev->sector_count = rd->size_sectors;
    dev->sector_size = BLOCK_SECTOR_SIZE;
    dev->ops = &ramdisk_ops;
    
    return 0;
}

void ramdisk_cleanup(struct block_device *dev) {
    if (dev && dev->private) {
        struct ramdisk_dev *rd = (struct ramdisk_dev*)dev->private;
        kfree(rd->data);
        kfree(rd);
        dev->private = NULL;
    }
}
