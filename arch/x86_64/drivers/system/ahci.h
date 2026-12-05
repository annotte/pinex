
#ifndef AHCI_H
#define AHCI_H

#include "types.h"

int ahci_init(void);
int ahci_present(void);
int ahci_read(u64 sector, u32 count, void *buffer);
int ahci_write(u64 sector, u32 count, const void *buffer);
u64 ahci_sectors(void);
u32 ahci_sector_size(void);
void ahci_register_block(void);

#endif
