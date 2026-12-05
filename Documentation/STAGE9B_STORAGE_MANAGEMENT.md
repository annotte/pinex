# Pinex — Stage 9B: persistent storage management interface

This increment connects the existing block-device and filesystem code to the
normal userspace workflow.

## Included

- `mount`, `umount`, and `blkid` are now part of the standard userspace/initrd
  build instead of being source-only utilities.
- `/mnt` and `/media` are created in the in-memory root as mount points.
- `blkid` requests a partition rescan and lists physical disks and discovered
  MBR/GPT partitions, including detected filesystem types.
- `mount <device> <directory> [fstype]` requests a rescan and mounts supported
  ext2, FAT32, or ISO9660 volumes. Use either `hda1` or `/dev/hda1` for a device.
- `umount <directory>` asks the VFS to flush the backing block device before
  releasing the mount. If the device reports a flush error, the mount remains
  active so the operation can be retried.
- `sync` flushes physical block devices through the AHCI/USB block adapters.

## Current limitations

- ext2, FAT32, and ISO9660 filesystem drivers still mount read-only. The block
  layer can write and flush sectors, but filesystem metadata updates and file
  creation are not enabled yet. This stage therefore provides persistent
  filesystem access for reading, not general-purpose persistent file writes.
- AHCI currently registers the first detected SATA port as `hda`; USB Mass
  Storage registers one device. Multi-disk AHCI enumeration is not part of this
  increment.
- Partition scanning remains explicit (via `blkid` or `mount`) rather than
  blocking early boot.

## Basic use in Pinex

```sh
blkid
mount hda1 /mnt
ls /mnt
umount /mnt
sync
```

For an unpartitioned ext2 disk, use its whole-device name, for example:

```sh
mount hda /mnt ext2
```

Do not run `mount` on a filesystem that is mounted read-write by another OS.
This kernel's current filesystem drivers are read-only, but external changes
made while mounted can still invalidate cached metadata and should be avoided.
