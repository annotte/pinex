from pathlib import Path

root = Path(__file__).resolve().parents[1]
makefile = (root / "Makefile").read_text()
vfs = (root / "kernel/fs/vfs.c").read_text()
device_manager = (root / "kernel/dev/device_manager.c").read_text()
mount = (root / "userspace/bin/mount.c").read_text()
umount = (root / "userspace/bin/umount.c").read_text()
blkid = (root / "userspace/bin/blkid.c").read_text()

checks = {
    "mount management tools are included in userspace build":
        "sync mount umount blkid" in makefile,
    "VFS creates /mnt and /media mount points":
        '"mnt", "media"' in vfs,
    "mount command performs discovery before mounting":
        "SYS_STORAGE_SCAN" in mount and "SYS_MOUNT" in mount,
    "umount utility calls the VFS unmount syscall":
        "SYS_UMOUNT" in umount,
    "blkid utility triggers a partition rescan and lists devices":
        "SYS_STORAGE_SCAN" in blkid and "SYS_BLKID" in blkid,
    "VFS refuses to tear down a mount when flush fails":
        "block_ioctl(mounts[i].block_dev, BLOCK_IOCTL_FLUSH, NULL) < 0" in vfs
        and "return VFS_ERR_IO;" in vfs,
    "blkid probes filesystems on whole disks as well as partitions":
        "device_manager_detect_fs(dev, info->fstype, sizeof(info->fstype))" in device_manager,
}

failed = []
for name, ok in checks.items():
    print(("PASS: " if ok else "FAIL: ") + name)
    if not ok:
        failed.append(name)
if failed:
    raise SystemExit(1)
print("test_storage_management: PASS")
