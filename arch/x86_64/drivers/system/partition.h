
#ifndef PARTITION_H
#define PARTITION_H

#include "types.h"
#include "block.h"

int partition_scan_all(void);
int partition_scan_device(struct block_device *disk);

#endif
