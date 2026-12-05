# Pinex — Stage 9C: writable persistent filesystem

> Historical Stage 9C documentation. Stage 10A supersedes its original
> single-group / 10-byte-dirent on-disk format with a standard ext2 layout.
> The kernel retains legacy read/write support for old Pinex images, but new
> builds use `pinex-root-v2.img`; see `Documentation/STAGE10A_EXT2_COMPATIBILITY.md`.

## What is writable

A volume is mounted read-write only when all of the following are true:

- The superblock UUID begins with `PINEX-STAGE2` and the volume label is
  `pinex-root`.
- The on-disk geometry matches the current native Pinex layout exactly
  (1 KiB blocks, one group, 32,768 blocks, 8,192 inodes, block bitmap at 3,
  inode bitmap at 4, inode table at 5).
- The block device supports writes, is not marked read-only, and is large
  enough to contain the declared filesystem.
- All reserved blocks 0 through 1028 are marked allocated in the block bitmap,
  and the superblock/group free counters agree.
- No unsupported ext2 feature flags are enabled.

Unknown or standard ext2 volumes, FAT32, ISO9660, damaged Pinex metadata, and
read-only block devices remain read-only.  The block layer also rejects writes
to devices marked read-only, and partitions inherit their parent device's
read-only state.

Supported persistent operations on a writable native Pinex volume:

- create regular files (`touch`, `open` with create flag)
- write/overwrite data, including direct and single-indirect blocks
- truncate files (`O_TRUNC`)
- create directories (`mkdir`)
- unlink regular files and empty directories (`rm` / `rmdir`)
- `sync` and `umount` flush the backing block device

VFS checks the open mode and inode permissions before filesystem writes.
`O_TRUNC` and the explicit truncate operation require a write-capable file
handle.

## Current limits and safety notes

- The on-disk block bitmap is one 1 KiB block, so new allocations are limited
to filesystem blocks 0–8191.  With the current metadata occupying blocks
0–1028, approximately 7 MiB is available for additional data/metadata.  The
32 MiB disk image size is retained for compatibility, but the remaining blocks
are currently not allocatable.
- File writes support 12 direct blocks plus 256 single-indirect blocks.  With
1 KiB blocks, the maximum writable file size is 268 KiB.
- Double/triple-indirect writes are not supported.  Unlink/truncate refuses
inodes that use double/triple-indirect blocks rather than partially freeing
them.
- FAT32 and ISO9660 remain read-only.
- `chmod`/`chown` changes are not persisted to disk yet.
- There is no journal or crash-atomic transaction layer.  `sync`/`umount`
flush device caches, but they cannot guarantee recovery after power loss in
the middle of a multi-block metadata update.  Keep backups and do not use this
format as the only copy of important data.
- The native Pinex directory records are not standard ext2 directory entries;
external operating systems should not mount this filesystem as ordinary ext2
read-write.

## Guest validation

Use the native Pinex disk image attached by the QEMU `run` target.  In the
running guest, first inspect the disk and mount it:

```sh
blkid
mount hda /mnt ext2
ls /mnt
```

The mount log should report `(Pinex read-write)`.  Use a root shell to write
under `/mnt` because it is normally owned by root:

```sh
sudo acsh
mkdir /mnt/pinex-data
echo "persisted by Pinex" > /mnt/pinex-data/hello.txt
cat /mnt/pinex-data/hello.txt
sync
umount /mnt
mount hda /mnt ext2
cat /mnt/pinex-data/hello.txt
umount /mnt
exit
```

The final `cat` must print `persisted by Pinex`.  This remount check verifies
that data and directory metadata came back from the block device rather than
only from in-memory VFS state.

The host regression `python3 tests/test_ext2_write.py` builds a temporary
native Pinex image in memory and checks create, multi-block/indirect writes,
truncate, mkdir, unlink, remount persistence, generic-volume read-only gating,
reserved-bitmap validation, and physical-device read-only gating.
Run the full suite with `make host-tests`.

## Build verification for this increment

- `make host-tests` — passed, including the ext2 persistent-write regression.
- `make -j2 kernel.bin` — kernel linked successfully.
- `make rootfs` — regenerated the 32 MiB `pinex-root.img` using the constrained
  Pinex bitmap geometry.
- The ext2 regression was also run against that generated `pinex-root.img` and
  passed using an in-memory block-device adapter.
- A live QEMU guest test was not run in the build environment (QEMU and
  `xorriso` are not installed there). Rebuild the ISO on a development host
  with `xorriso`, boot it with the generated root disk, and run the guest
  remount scenario above for final hardware-emulation validation.
