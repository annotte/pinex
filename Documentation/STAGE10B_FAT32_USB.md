# Pinex — Stage 10B: writable FAT32/VFAT and USB Mass Storage

This increment adds writable FAT32 support to the existing VFS and strengthens
USB Mass Storage Bulk-Only Transport (BOT) so USB disks can use the same block
and partition layers as AHCI disks.

## FAT32 capabilities

- Mount FAT32 volumes with `mount <device> <directory> fat32` or `vfat`.
- Read files and enumerate directories.
- Create files and directories; write and extend files; truncate and unlink
  files; remove empty directories.
- Follow FAT cluster chains across multiple clusters and update mirrored FATs.
- Allocate and free clusters and update a valid FAT32 FSInfo sector.
- Read and create short 8.3 names and ASCII VFAT long names (LFN).
- Preserve the first cluster and file size in the directory entry, so the data
  remains reachable after unmount/remount and is visible to Linux.
- Respect read-only block devices and the DOS read-only attribute.
- Flush the backing block device during unmount when the device supports flush.

The driver validates the BPB geometry and FAT32 cluster count before mounting.
It supports 512-byte logical sectors and the VFS maximum file size of 512 KiB.
The VFS currently limits a component name to 63 bytes. Non-ASCII UTF-16 LFN
characters are displayed as `?`; creating names containing non-ASCII characters
is rejected. FAT12, FAT16, exFAT, FAT timestamps, and full Unicode case-folding
are not implemented by this driver.

## USB Mass Storage path

The existing USB host-controller and SCSI block-device code is connected to the
same block layer. The Mass Storage driver accepts the SCSI-transparent / Bulk-
Only Transport interface (class `08`, subclass `06`, protocol `50`), validates
512-byte logical blocks, and registers the first detected mass-storage device
as `sda`. SCSI READ10/WRITE10 requests are split into at most eight sectors per
bulk data transfer so each xHCI DMA transfer fits in one page. xHCI now has
separate bulk IN and OUT endpoint rings; interrupt endpoints retain their
separate transfer path.

USB partition discovery is deferred through the normal partition scanner. A
partitioned flash drive should therefore appear as `sda1`, while a FAT32
superfloppy can be mounted directly as `sda`.

USB controllers and physical flash drives have not been validated on every
hardware combination. The current USB stack supports one selected host
controller and the first matching mass-storage device. BOT reset recovery,
UAS, multiple USB mass-storage devices, hot-plug rescanning, and large xHCI
transfer chains are not implemented. The host regression validates the block
and filesystem code; a physical USB test is still required for hardware-level
sign-off.

## Host tests

Run the complete host regression suite:

```sh
make host-tests
```

The FAT32/VFAT test covers 8.3 and long names, directory creation, nested files,
multi-cluster I/O, zero-filled write gaps, truncate, unlink, unmount/remount
persistence, and read-only block-device protection.

## QEMU test disk (AHCI)

Create the generated FAT32 test volume and boot it as a second AHCI disk:

```sh
make run-fat32
```

In Pinex, the second disk should be `hdb`:

```sh
blkid
mount hdb /mnt fat32
ls /mnt
cat /mnt/hello.txt
mkdir /mnt/shared
echo "Created inside Pinex" > /mnt/shared/hello.txt
sync
umount /mnt
```

After shutting down QEMU, mount the image read-only in Linux:

```sh
sudo mount -t vfat -o loop,ro pinex-fat32-test.img /mnt
cat /mnt/shared/hello.txt
sudo umount /mnt
```

## QEMU test USB flash drive

The same generated FAT32 image can be exposed through an emulated xHCI USB
controller and USB Mass Storage device:

```sh
make run-fat32-usb
```

In Pinex, inspect `blkid`. A superfloppy image should appear as `sda`:

```sh
mount sda /mnt fat32
ls /mnt
cat /mnt/hello.txt
```

For a partitioned USB image or physical flash drive, use the partition shown by
`blkid`, commonly `sda1`. Always unmount the volume and shut down Pinex before
mounting the same image on the Linux host. Never mount a filesystem read-write
from Pinex and Linux at the same time.
