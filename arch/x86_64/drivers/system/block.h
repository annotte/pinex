#ifndef BLOCK_H
#define BLOCK_H

#include "types.h"

#define BLOCK_MAX_DEVICES   32
#define BLOCK_SECTOR_SIZE   512
#define BLOCK_DEFAULT_TIMEOUT_MS 2000
#define BLOCK_FLAG_READONLY 0x00000001u
#define BLOCK_FLAG_PARTITION 0x00000002u
#define BLOCK_FLAG_REMOVABLE 0x00000004u

#define BLOCK_IOCTL_FLUSH   1
#define BLOCK_IOCTL_INFO    2

struct block_device;

typedef int (*block_read_fn)(void *dev, u64 sector, u32 count, void *buffer);
typedef int (*block_write_fn)(void *dev, u64 sector, u32 count, const void *buffer);
typedef int (*block_read_timed_fn)(void *dev, u64 sector, u32 count, void *buffer, u32 timeout_ms);
typedef int (*block_write_timed_fn)(void *dev, u64 sector, u32 count, const void *buffer, u32 timeout_ms);

typedef struct block_dev_ops {
    block_read_fn read;
    block_write_fn write;
    int (*ioctl)(void *dev, int cmd, void *arg);
    block_read_timed_fn read_timed;
    block_write_timed_fn write_timed;
} block_dev_ops_t;

struct block_device {
    char name[32];
    u64 sector_count;
    u32 sector_size;
    u32 flags;
    void *private;
    block_dev_ops_t *ops;
    struct block_device *parent;
    u64 start_lba;
    bool in_use;
};

int block_init(void);
int block_register(struct block_device *dev);
int block_unregister(const char *name);
struct block_device *block_get(const char *name);
struct block_device *block_get_by_index(int index);
int block_read_timeout(struct block_device *dev, u64 sector, u32 count, void *buffer, u32 timeout_ms);
int block_write_timeout(struct block_device *dev, u64 sector, u32 count, const void *buffer, u32 timeout_ms);
int block_read(struct block_device *dev, u64 sector, u32 count, void *buffer);
int block_write(struct block_device *dev, u64 sector, u32 count, const void *buffer);
int block_ioctl(struct block_device *dev, int cmd, void *arg);
int block_count(void);
const char *block_name(const struct block_device *dev);

struct ramdisk_dev {
    void *data;
    u64 size_sectors;
};

int ramdisk_init(struct block_device *dev, u32 size_mb);
void ramdisk_cleanup(struct block_device *dev);

#endif
