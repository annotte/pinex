# Stage 9A — Block-device write and cache flush foundation

This increment prepares Pinex's block layer for persistent writable filesystems.
It does not yet make ext2 or FAT32 writable; both filesystem drivers still mount
read-only until the VFS create/unlink hooks and on-disk metadata updates are added.

## Changes

- USB Mass Storage now issues SCSI WRITE(10) commands in bounded 64-sector chunks.
- USB READ(10)/WRITE(10) command blocks encode LBAs and transfer lengths in SCSI
  big-endian byte order. The previous READ(10) builder reversed the LBA bytes.
- USB BOT completion checks validate the CSW signature, tag, residue, and status.
- The USB block adapter translates a complete sector transfer to the block layer's
  zero-on-success convention (and rejects partial transfers).
- USB Mass Storage implements SYNCHRONIZE CACHE(10).
- AHCI implements FLUSH CACHE EXT (or FLUSH CACHE when LBA48 is unavailable),
  selecting the command only when IDENTIFY reports valid command-set words.
- Partition flush requests are forwarded to the parent physical disk.
- `vfs_sync_block_devices()` flushes physical devices, and `SYS_STORAGE_SYNC` is
  exposed through the `/bin/sync` utility.

## Validation

`make host-tests` includes byte-exact SCSI CDB tests and source-wiring guards.
The kernel build compiles the AHCI, USB MSD, partition, VFS, and syscall changes.
A live write/read/flush round-trip on physical or QEMU hardware is still required.

## Next increment

Implement filesystem-level write, create, and directory-entry persistence. Until
that work lands, ext2, FAT32, and ISO9660 remain read-only at the VFS layer.
