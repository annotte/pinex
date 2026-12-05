#ifndef PINEX_DEVICE_MANAGER_H
#define PINEX_DEVICE_MANAGER_H

#include <types.h>
#include <block.h>
#include <storage.h>

#define DEVICE_FS_UNKNOWN 0
#define DEVICE_FS_EXT2    1
#define DEVICE_FS_FAT32   2
#define DEVICE_FS_ISO9660 3

int device_manager_init(void);
int device_manager_register_block(struct block_device *dev);
int device_manager_sync(void);
int device_manager_request_partition_scan(void);
int device_manager_run_deferred_scan(void);
int device_manager_scan_pending(void);
int device_manager_rescan(void);
struct block_device *device_manager_get(int index);
int device_manager_count(void);
struct block_device *device_manager_get_ordinal(int ordinal);
int device_manager_fill_info(struct block_device *dev, struct pinex_blkinfo *info);
int device_manager_detect_fs(struct block_device *dev, char *name, size_t name_size);
int device_manager_find_fs(const char *device_name, char *name, size_t name_size);

#endif
