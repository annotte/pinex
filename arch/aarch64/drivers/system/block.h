
#ifndef BLOCK_H
#define BLOCK_H

#include "types.h"

#define BLOCK_MAX_DEVICES   4
#define BLOCK_SECTOR_SIZE   512

struct block_dev_ops {
    int (*read)(void *dev, u32 sector, u32 count, void *buffer);
    int (*write)(void *dev, u32 sector, u32 count, const void *buffer);
    int (*ioctl)(void *dev, int cmd, void *arg);
};

struct block_device {
    char name[32];
    u32 sector_count;
    u32 sector_size;
    void *private;
    struct block_dev_ops *ops;
    bool in_use;
};

int block_register(struct block_device *dev);
int block_unregister(const char *name);
struct block_device *block_get(const char *name);
int block_read(struct block_device *dev, u32 sector, u32 count, void *buffer);
int block_write(struct block_device *dev, u32 sector, u32 count, const void *buffer);
struct ramdisk_dev {
    void *data;
    u32 size_sectors;
};

int ramdisk_init(struct block_device *dev, u32 size_mb);
void ramdisk_cleanup(struct block_device *dev);

#endif
