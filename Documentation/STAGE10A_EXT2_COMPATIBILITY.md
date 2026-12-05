# Stage 10A — Linux-compatible ext2 root disk

## What changed

- Root filesystem images are now generated as plain ext2 with 1 KiB blocks.
- The 32 MiB volume uses four block groups of 8192 blocks each. Every group's
  block bitmap therefore describes exactly one group's addressable blocks.
- The 8192 inodes are distributed over four groups (2048 inodes per group).
- Every group has its own block bitmap, inode bitmap, and inode table.
- Backup superblocks and group descriptor tables are written in every group;
  the sparse-super feature is intentionally disabled.
- The ext2 `FILETYPE` incompat feature is enabled, and directory entries use
  the standard 8-byte header with a 16-bit `rec_len`.
- The kernel driver understands the new grouped layout and updates backup
  superblocks and descriptor tables when allocation counters change.
- The driver also retains read/write support for the older Pinex-specific
  single-bitmap / 10-byte-directory-entry image format, identified by its
  existing UUID and label. That legacy format is not Linux-mountable.

## Disk image paths

The default QEMU disk has been moved to `pinex-root-v2.img`. This avoids
silently overwriting an existing `pinex-root.img` containing user data.
`make rootfs` or `make run` builds the new image from `sysroot` when needed.

Keep the old `pinex-root.img` as a backup. It can still be mounted by the
legacy-compatible Pinex driver, but it is not standard ext2 and must not be
repaired with `e2fsck`.

## Host validation

- `make host-tests`
- `make -j2 kernel.bin`
- `tests/test_ext2_mkfs_compat.py` checks the on-disk group descriptors,
  allocation bitmaps, backup superblocks, and standard directory-entry layout.
- When `e2fsck` and `debugfs` are installed, `make rootfs` and the format test
  also run them against the generated image. `e2fsck` is invoked with `-fn`
  (read-only verification), and `debugfs` lists the root directory.

## Linux validation after rebuilding

With QEMU fully stopped and the new disk image generated:

```sh
sudo e2fsck -fn pinex-root-v2.img
sudo debugfs -R 'ls -l /' pinex-root-v2.img
sudo mkdir -p /mnt/pinex-disk
sudo mount -t ext2 -o loop,ro pinex-root-v2.img /mnt/pinex-disk
```

The `e2fsck` check should report a clean filesystem. The mount is deliberately
read-only for the first compatibility test. Unmount with `sudo umount
/mnt/pinex-disk` before starting QEMU with the same image.
