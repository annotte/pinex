#!/usr/bin/env python3
"""Guard the VFS O_APPEND path that backs PMP's installed-package index."""
from pathlib import Path

root = Path(__file__).resolve().parents[1]
vfs = (root / "kernel/fs/vfs.c").read_text(encoding="utf-8")
pmp = (root / "userspace/bin/pmp.c").read_text(encoding="utf-8")
assert "#define VFS_O_APPEND 0x0400u" in vfs
write_body = vfs.split("int vfs_write(int fd, const void *buf, size_t size)", 1)[1]
append_check = "if (file->flags & VFS_O_APPEND)\n        file->pos = file->inode->size;"
assert append_check in write_body, "vfs_write must seek to EOF for every append write"
assert write_body.index(append_check) < write_body.index("file->inode->ops->write")
assert "O_WRONLY | O_CREAT | O_APPEND" in pmp
print("VFS O_APPEND regression guard: PASS")
