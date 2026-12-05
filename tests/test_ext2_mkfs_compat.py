#!/usr/bin/env python3
"""Validate the on-disk ext2 group/bitmap/directory layout generated for Pinex."""
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
BLOCK = 1024
BITS = BLOCK * 8


def u16(buf, off): return struct.unpack_from("<H", buf, off)[0]
def u32(buf, off): return struct.unpack_from("<I", buf, off)[0]
def bit(buf, n): return (buf[n >> 3] >> (n & 7)) & 1


def validate_image(image, expect_seed_file=False):
    image = pathlib.Path(image)
    data = image.read_bytes()
    sb = data[BLOCK:2 * BLOCK]
    assert u16(sb, 56) == 0xEF53, "ext2 magic"
    assert u32(sb, 4) == 32768, "block count"
    assert u32(sb, 20) == 1, "first data block"
    assert u32(sb, 32) == 8192, "blocks per group must fit one bitmap"
    assert u32(sb, 40) == 2048, "inodes per group"
    assert u16(sb, 88) == 128, "inode size"
    assert u32(sb, 96) == 0x2, "FILETYPE incompat feature"

    gdt = data[2 * BLOCK:3 * BLOCK]
    group_meta = []
    total_free_blocks = 0
    total_free_inodes = 0
    for g in range(4):
        off = g * 32
        bb, ib, it = u32(gdt, off), u32(gdt, off + 4), u32(gdt, off + 8)
        free_b, free_i = u16(gdt, off + 12), u16(gdt, off + 14)
        dirs = u16(gdt, off + 16)
        start = 1 + g * 8192
        assert (bb, ib, it) == (start + 2, start + 3, start + 4), f"group {g} metadata addresses"
        assert dirs >= (1 if g == 0 else 0), "directory count includes root in group 0"
        bbmap = data[bb * BLOCK:(bb + 1) * BLOCK]
        ibmap = data[ib * BLOCK:(ib + 1) * BLOCK]
        span = min(8192, 32768 - start)
        assert all(bit(bbmap, b) for b in range(260)), f"group {g} reserved metadata bits"
        assert all(bit(bbmap, b) for b in range(span, BITS)), f"group {g} invalid tail bits"
        assert sum(1 for b in range(span) if not bit(bbmap, b)) == free_b, f"group {g} free block count"
        assert all(bit(ibmap, b) for b in range(10 if g == 0 else 0)), "reserved inode bits"
        assert all(bit(ibmap, b) for b in range(2048, BITS)), f"group {g} inode bitmap tail"
        assert sum(1 for b in range(2048) if not bit(ibmap, b)) == free_i, f"group {g} free inode count"
        total_free_blocks += free_b
        total_free_inodes += free_i
        group_meta.append((start, bb, ib, it))

    assert u32(sb, 12) == total_free_blocks, "superblock free-block count"
    assert u32(sb, 16) == total_free_inodes, "superblock free-inode count"

    # Every block group has its backup superblock and GDT (no sparse_super feature).
    for g, (start, _bb, _ib, _it) in enumerate(group_meta):
        backup_sb = data[start * BLOCK:(start + 1) * BLOCK]
        assert u16(backup_sb, 90) == g, f"backup superblock group number {g}"
        assert backup_sb[:90] == sb[:90] and backup_sb[92:] == sb[92:], f"backup superblock {g}"
        backup_gdt = data[(start + 1) * BLOCK:(start + 2) * BLOCK]
        assert backup_gdt == gdt, f"backup group descriptor table {g}"

    # Check that root uses the standard 8-byte ext2 directory-entry header.
    root_inode_table = group_meta[0][3]
    root_inode_off = root_inode_table * BLOCK + 128  # inode 2
    root_inode = data[root_inode_off:root_inode_off + 128]
    root_dir_block = u32(root_inode, 40)
    root_dir = data[root_dir_block * BLOCK:(root_dir_block + 1) * BLOCK]
    root_name = None
    pos = 0
    while pos < BLOCK:
        ino = u32(root_dir, pos)
        rec_len = u16(root_dir, pos + 4)
        name_len = root_dir[pos + 6]
        file_type = root_dir[pos + 7]
        assert rec_len >= 8 and rec_len % 4 == 0 and pos + rec_len <= BLOCK
        name = root_dir[pos + 8:pos + 8 + name_len]
        if name not in (b".", b".."):
            root_name = (ino, file_type)
        pos += rec_len
        if pos == BLOCK:
            break
    assert root_name and root_name[1] in (1, 2), "root directory standard FILETYPE dirent"

    # Use native e2fsprogs as an additional oracle when available.
    if shutil.which("e2fsck"):
        subprocess.run(["e2fsck", "-fn", str(image)], check=True)
    else:
        print("SKIP: e2fsck not installed; structural ext2 checks passed")
    if shutil.which("debugfs"):
        if expect_seed_file:
            out = subprocess.check_output(
                ["debugfs", "-R", "cat /etc/nested/hello.txt", str(image)],
                stderr=subprocess.STDOUT, text=True)
            assert "hello from compatible ext2" in out
        else:
            subprocess.run(["debugfs", "-R", "ls -l /", str(image)], check=True,
                           stdout=subprocess.DEVNULL)
    else:
        print("SKIP: debugfs not installed; standard directory-entry checks passed")

    print("ext2 mkfs compatibility: PASS (4 groups, per-group bitmaps, backups, standard dirents)")


if len(sys.argv) > 1:
    validate_image(sys.argv[1])
else:
    with tempfile.TemporaryDirectory(prefix="pinex-ext2-format-") as td:
        tmp = pathlib.Path(td)
        root = tmp / "root"
        (root / "bin").mkdir(parents=True)
        (root / "etc" / "nested").mkdir(parents=True)
        (root / "etc" / "nested" / "hello.txt").write_text("hello from compatible ext2\n")
        image = tmp / "root.img"
        subprocess.run([sys.executable, str(ROOT / "tools/mkrootfs.py"), str(image), str(root)],
                       check=True, cwd=ROOT)
        validate_image(image, expect_seed_file=True)
