#!/usr/bin/env python3
"""Build a plain, Linux-compatible ext2 image for Pinex (1 KiB blocks)."""
import os
import struct
import sys
import time

BLOCK = 1024
INODE_SIZE = 128
BLOCKS = 32768                 # 32 MiB
INODES = 8192
FIRST_DATA = 1                 # ext2 with 1 KiB blocks
BLOCKS_PER_GROUP = 8192        # one 1 KiB bitmap describes exactly 8192 blocks
INODES_PER_GROUP = 2048
GROUPS = 4
INODE_TABLE_BLOCKS = (INODES_PER_GROUP * INODE_SIZE + BLOCK - 1) // BLOCK

EXT2_S_IFREG = 0x8000
EXT2_S_IFDIR = 0x4000
EXT2_FT_REG_FILE = 1
EXT2_FT_DIR = 2


def align4(n):
    return (n + 3) & ~3


def bit_set(arr, n):
    arr[n >> 3] |= 1 << (n & 7)


def bit_get(arr, n):
    return (arr[n >> 3] >> (n & 7)) & 1


def group_start(group):
    return FIRST_DATA + group * BLOCKS_PER_GROUP


def group_block_count(group):
    start = group_start(group)
    return max(0, min(BLOCKS_PER_GROUP, BLOCKS - start))


def group_metadata(group):
    """No sparse_super feature: every group has backup SB+GDT then bitmaps/table."""
    start = group_start(group)
    return {
        "super": start,
        "gdt": start + 1,
        "block_bitmap": start + 2,
        "inode_bitmap": start + 3,
        "inode_table": start + 4,
    }


def pack_super(free_blocks, free_inodes, now, group_no=0):
    buf = bytearray(BLOCK)

    def w32(off, value):
        struct.pack_into("<I", buf, off, value)

    def w16(off, value):
        struct.pack_into("<H", buf, off, value)

    w32(0, INODES)
    w32(4, BLOCKS)
    w32(8, 0)                         # reserved blocks
    w32(12, free_blocks)
    w32(16, free_inodes)
    w32(20, FIRST_DATA)
    w32(24, 0)                        # 1 KiB block size
    w32(28, 0)                        # fragment size
    w32(32, BLOCKS_PER_GROUP)
    w32(36, BLOCKS_PER_GROUP)
    w32(40, INODES_PER_GROUP)
    w32(44, 0)
    w32(48, now)
    w16(52, 0)
    w16(54, 20)
    w16(56, 0xEF53)
    w16(58, 1)                        # filesystem clean
    w16(60, 1)                        # continue on errors
    w16(62, 0)
    w32(64, now)
    w32(68, 0)
    w32(72, 0)                        # Linux creator OS
    w32(76, 1)                        # dynamic revision
    w16(80, 0)
    w16(82, 0)
    w32(84, 11)                       # first non-reserved inode
    w16(88, INODE_SIZE)
    w16(90, group_no)
    w32(92, 0)                        # compatible features
    w32(96, 0x0002)                   # FILETYPE: 8-byte ext2 directory entries
    w32(100, 0)                       # read-only compatible features
    buf[104:120] = b"PINEX-STAGE2\0\0\0\0"
    buf[120:136] = b"pinex-root\0" + b"\0" * 5
    return buf


def mode_for(is_dir):
    return (EXT2_S_IFDIR if is_dir else EXT2_S_IFREG) | 0o755


def make_image(rootdir, out):
    if BLOCKS_PER_GROUP > BLOCK * 8:
        raise SystemExit("block bitmap cannot describe a complete block group")
    if GROUPS != (BLOCKS - FIRST_DATA + BLOCKS_PER_GROUP - 1) // BLOCKS_PER_GROUP:
        raise SystemExit("incorrect block group count")

    files = []
    dirs = ["/"]
    for dp, _dns, fns in os.walk(rootdir):
        rel = os.path.relpath(dp, rootdir)
        d = "/" if rel == "." else "/" + rel.replace(os.sep, "/")
        if d not in dirs:
            dirs.append(d)
        for fn in fns:
            files.append("/" + (rel.replace(os.sep, "/") + "/" if rel != "." else "") + fn)
    dirs = sorted(set(dirs), key=lambda x: (x.count("/"), x))

    ino_for = {"/": 2}
    next_ino = 11
    for d in dirs:
        if d == "/":
            continue
        ino_for[d] = next_ino
        next_ino += 1
    for f in sorted(files):
        ino_for[f] = next_ino
        next_ino += 1
    used_inode_limit = next_ino - 1  # includes the reserved inode numbers 1..10
    if used_inode_limit > INODES:
        raise SystemExit("too many files for the configured inode count")

    img = bytearray(BLOCKS * BLOCK)
    used_blocks = set()
    metadata = [group_metadata(g) for g in range(GROUPS)]
    for g, md in enumerate(metadata):
        start = group_start(g)
        end = start + group_block_count(g)
        for b in range(md["super"], md["inode_table"] + INODE_TABLE_BLOCKS):
            if b >= end:
                raise SystemExit(f"group {g} metadata exceeds group boundary")
            used_blocks.add(b)

    cursor = FIRST_DATA

    def alloc_block():
        nonlocal cursor
        while cursor < BLOCKS and cursor in used_blocks:
            cursor += 1
        if cursor >= BLOCKS:
            raise SystemExit("image full")
        b = cursor
        used_blocks.add(b)
        cursor += 1
        return b

    children = {d: [] for d in dirs}
    for path, ino in ino_for.items():
        if path == "/":
            continue
        parent = path.rsplit("/", 1)[0] or "/"
        children[parent].append((path.rsplit("/", 1)[1], ino, path in children))

    inode_records = {}
    dir_blocks = {}
    for d in dirs:
        b = alloc_block()
        dir_blocks[d] = [b]
        data = bytearray(BLOCK)
        parent = "/" if d == "/" else (d.rsplit("/", 1)[0] or "/")
        entries = [(".", ino_for[d], True), ("..", ino_for[parent], True)]
        entries += children[d]
        pos = 0
        for idx, (name, ino, is_dir) in enumerate(entries):
            nb = name.encode("utf-8")
            need = align4(8 + len(nb))
            rec_len = BLOCK - pos if idx == len(entries) - 1 else need
            if pos + rec_len > BLOCK:
                raise SystemExit(f"directory too large: {d}")
            struct.pack_into("<I H B B", data, pos, ino, rec_len, len(nb),
                             EXT2_FT_DIR if is_dir else EXT2_FT_REG_FILE)
            data[pos + 8:pos + 8 + len(nb)] = nb
            pos += rec_len
        img[b * BLOCK:(b + 1) * BLOCK] = data
        inode_records[d] = (mode_for(True), BLOCK, [b])

    for f in files:
        with open(os.path.join(rootdir, f.lstrip("/")), "rb") as fh:
            data = fh.read()
        blocks = []
        for off in range(0, len(data), BLOCK):
            b = alloc_block()
            blocks.append(b)
            chunk = data[off:off + BLOCK]
            img[b * BLOCK:b * BLOCK + len(chunk)] = chunk
        inode_records[f] = (mode_for(False), len(data), blocks)

    inode_bytes = bytearray(INODE_SIZE * INODES)
    for path, ino in ino_for.items():
        off = (ino - 1) * INODE_SIZE
        mode, size, blocks = inode_records[path]
        i_block = [0] * 15
        indirect_blocks = 0
        for i, b in enumerate(blocks[:12]):
            i_block[i] = b
        remaining = blocks[12:]
        if remaining:
            cap = BLOCK // 4
            ind = alloc_block()
            indirect_blocks += 1
            i_block[12] = ind
            for j, b in enumerate(remaining[:cap]):
                struct.pack_into("<I", img, ind * BLOCK + j * 4, b)
            remaining2 = remaining[cap:]
            if remaining2:
                doub = alloc_block()
                indirect_blocks += 1
                i_block[13] = doub
                for base in range(0, len(remaining2), cap):
                    sub = alloc_block()
                    indirect_blocks += 1
                    struct.pack_into("<I", img, doub * BLOCK + (base // cap) * 4, sub)
                    for j, b in enumerate(remaining2[base:base + cap]):
                        struct.pack_into("<I", img, sub * BLOCK + j * 4, b)
                if len(remaining2) > cap * cap:
                    raise SystemExit("file too large for ext2 double-indirect builder")
        i_blocks = (len(blocks) + indirect_blocks) * (BLOCK // 512)
        links = (2 + sum(1 for _name, _ino, child_is_dir in children[path] if child_is_dir)) \
            if path in dir_blocks else 1
        struct.pack_into("<HHI4IHH3I15I3I12s", inode_bytes, off,
                         mode, 0, size, 0, 0, 0, 0, 0,
                         links, i_blocks, 0, 0, *i_block, 0, 0, 0, b"\0" * 12)

    # Place each group's inode table at the block named by its group descriptor.
    table_bytes = INODES_PER_GROUP * INODE_SIZE
    for g, md in enumerate(metadata):
        src_off = g * table_bytes
        img[md["inode_table"] * BLOCK:md["inode_table"] * BLOCK + table_bytes] = \
            inode_bytes[src_off:src_off + table_bytes]

    # The inode bitmap reserves inode numbers 1..10 and marks actual inodes.
    inode_bitmaps = []
    used_dirs = [0] * GROUPS
    for path in dirs:
        used_dirs[(ino_for[path] - 1) // INODES_PER_GROUP] += 1
    for g in range(GROUPS):
        ib = bytearray(BLOCK)
        first_ino = g * INODES_PER_GROUP + 1
        valid = min(INODES_PER_GROUP, INODES - g * INODES_PER_GROUP)
        for bit in range(valid):
            ino = first_ino + bit
            if ino <= 10 or ino in ino_for.values():
                bit_set(ib, bit)
        for bit in range(valid, BLOCK * 8):
            bit_set(ib, bit)
        inode_bitmaps.append(ib)
        md = metadata[g]
        img[md["inode_bitmap"] * BLOCK:(md["inode_bitmap"] + 1) * BLOCK] = ib

    # Block bitmaps are group-relative: bit 0 represents FIRST_DATA + group*BPG.
    block_bitmaps = []
    free_blocks_by_group = []
    for g in range(GROUPS):
        bb = bytearray(BLOCK)
        start = group_start(g)
        span = group_block_count(g)
        for bit in range(span):
            if start + bit in used_blocks:
                bit_set(bb, bit)
        for bit in range(span, BLOCK * 8):
            bit_set(bb, bit)
        free = sum(1 for bit in range(span) if not bit_get(bb, bit))
        free_blocks_by_group.append(free)
        block_bitmaps.append(bb)
        md = metadata[g]
        img[md["block_bitmap"] * BLOCK:(md["block_bitmap"] + 1) * BLOCK] = bb

    free_inodes_by_group = []
    for g, ib in enumerate(inode_bitmaps):
        valid = min(INODES_PER_GROUP, INODES - g * INODES_PER_GROUP)
        free_inodes_by_group.append(sum(1 for bit in range(valid) if not bit_get(ib, bit)))

    free_blocks = sum(free_blocks_by_group)
    free_inodes = sum(free_inodes_by_group)
    now = int(time.time())
    for g, md in enumerate(metadata):
        # Primary and backup superblocks / group descriptor tables.
        sb = pack_super(free_blocks, free_inodes, now, g)
        img[md["super"] * BLOCK:(md["super"] + 1) * BLOCK] = sb

    gdt = bytearray(BLOCK)
    for g, md in enumerate(metadata):
        struct.pack_into("<IIIHHHHIII", gdt, g * 32,
                         md["block_bitmap"], md["inode_bitmap"], md["inode_table"],
                         free_blocks_by_group[g], free_inodes_by_group[g],
                         used_dirs[g], 0, 0, 0, 0)
    # One descriptor block, copied after each group's superblock (no sparse_super feature).
    for md in metadata:
        img[md["gdt"] * BLOCK:(md["gdt"] + 1) * BLOCK] = gdt

    with open(out, "wb") as fh:
        fh.write(img)
    print(f"[ROOTFS] {out}: {len(img)} bytes, {len(files)} files, {len(dirs)} dirs, "
          f"{GROUPS} ext2 groups, {free_blocks} free blocks, {free_inodes} free inodes")


def main():
    if len(sys.argv) != 3:
        print("usage: mkrootfs.py OUT ROOTDIR", file=sys.stderr)
        return 2
    make_image(sys.argv[2], sys.argv[1])
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
