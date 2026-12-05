#ifndef PINEX_SCSI_RW10_H
#define PINEX_SCSI_RW10_H

#include <types.h>

#define SCSI_CMD_READ10  0x28
#define SCSI_CMD_WRITE10 0x2A
#define SCSI_CMD_SYNCHRONIZE_CACHE10 0x35

typedef struct __attribute__((packed)) {
    u8 opcode;
    u8 flags;
    u8 lba[4];
    u8 group_number;
    u8 transfer_length[2];
    u8 control;
} scsi_rw10_cdb_t;

static inline void scsi_rw10_init(scsi_rw10_cdb_t *cmd, u8 opcode,
                                  u32 lba, u16 sectors) {
    if (!cmd) return;
    cmd->opcode = opcode;
    cmd->flags = 0;
    cmd->lba[0] = (u8)(lba >> 24);
    cmd->lba[1] = (u8)(lba >> 16);
    cmd->lba[2] = (u8)(lba >> 8);
    cmd->lba[3] = (u8)lba;
    cmd->group_number = 0;
    cmd->transfer_length[0] = (u8)(sectors >> 8);
    cmd->transfer_length[1] = (u8)sectors;
    cmd->control = 0;
}

#endif
