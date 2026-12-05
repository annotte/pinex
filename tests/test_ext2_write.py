#!/usr/bin/env python3
import os
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
HOSTCC = os.environ.get("HOSTCC", "gcc")

with tempfile.TemporaryDirectory(prefix="pinex-ext2-write-") as td:
    tmp = pathlib.Path(td)
    rootdir = tmp / "root"
    (rootdir / "bin").mkdir(parents=True)
    (rootdir / "etc").mkdir()
    (rootdir / "etc" / "seed.txt").write_text("seed data for ext2 mount\n")
    image = tmp / "root.img"
    subprocess.run([sys.executable, str(ROOT / "tools/mkrootfs.py"), str(image), str(rootdir)],
                   check=True, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)

    exe = tmp / "test_ext2_write"
    cmd = [HOSTCC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-fno-builtin",
           "-I", str(ROOT), "-I", str(ROOT / "include"),
           "-I", str(ROOT / "kernel/fs"),
           "-I", str(ROOT / "arch/x86_64/drivers/system"),
           "-I", str(ROOT / "arch/x86_64/drivers/video"),
           "-I", str(ROOT / "arch/x86_64/boot"),
           "-o", str(exe), str(ROOT / "tests/test_ext2_write.c"),
           str(ROOT / "kernel/fs/ext2.c")]
    subprocess.run(cmd, check=True, cwd=ROOT)
    subprocess.run([str(exe), str(image)], check=True, cwd=ROOT)

    # Keep read/write regression coverage for the previous private Pinex image
    # format while new builds move to standard grouped ext2.
    legacy_fixture = ROOT / "tests/fixtures/pinex-root-legacy-template.img"
    if legacy_fixture.exists():
        print("[HOST-TEST] legacy Pinex disk backward compatibility")
        subprocess.run([str(exe), str(legacy_fixture)], check=True, cwd=ROOT)

# Source guards ensure the format safety and VFS/block-layer gates cannot silently regress.
ext2 = (ROOT / "kernel/fs/ext2.c").read_text()
vfs = (ROOT / "kernel/fs/vfs.c").read_text()
block = (ROOT / "arch/x86_64/drivers/system/block.c").read_text()
part = (ROOT / "arch/x86_64/drivers/system/partition.c").read_text()
checks = {
    "writable support is gated by Pinex UUID and label":
        '"PINEX-STAGE2"' in ext2 and '"pinex-root"' in ext2 and "fs->writable = fs->pinex_layout" in ext2,
    "filesystem bitmap and group descriptor geometry is initialized":
        "fs->bitmap_bits = fs->block_size * 8u" in ext2 and "fs->bgd_blocks =" in ext2,
    "reserved metadata blocks must stay allocated before enabling writes":
        "ext2_pinex_reserved_bitmap_valid(fs)" in ext2 and "inode_table_blocks" in ext2,
    "read-only block devices reject writes":
        "dev->flags & BLOCK_FLAG_READONLY" in block,
    "partitions inherit parent read-only state":
        "parent->flags & BLOCK_FLAG_READONLY" in part,
    "rootfs builder uses ext2 groups whose bitmaps fit one block":
        "BLOCKS_PER_GROUP = 8192" in (ROOT / "tools/mkrootfs.py").read_text() and
        "INODES_PER_GROUP = 2048" in (ROOT / "tools/mkrootfs.py").read_text(),
    "VFS checks open write mode and inode permissions before filesystem writes":
        "(file->flags & 3u) == 0" in vfs and "vfs_check_permission(file->inode, 2)" in vfs,
    "O_TRUNC requires a write-capable descriptor":
        "if ((flags & 3u) == 0) return VFS_ERR_PERM;" in vfs and
        "int vfs_truncate(int fd)" in vfs,
}
for label, ok in checks.items():
    print(("PASS: " if ok else "FAIL: ") + label)
if not all(checks.values()):
    raise SystemExit(1)
subprocess = __import__("subprocess")
subprocess.run([sys.executable, str(ROOT / "tests/test_ext2_mkfs_compat.py")], check=True, cwd=ROOT)
print("test_ext2_write: PASS")
