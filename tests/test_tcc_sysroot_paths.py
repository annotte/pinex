#!/usr/bin/env python3
"""Source-level regression guard for Pinex's native TinyCC search paths."""
from pathlib import Path

root = Path(__file__).resolve().parents[1]
config = (root / "userspace/tcc/config.h").read_text()
makefile = (root / "Makefile").read_text()

assert '#define CONFIG_TCC_LIBPATHS "{B}:/lib:/usr/lib"' in config, \
    "TCC must search /lib (libtcc1.a) and /usr/lib (libc.a)"
assert "sysroot/bin/tcc" in makefile.split("INITRD_TARGETS =", 1)[1].splitlines()[0], \
    "changing TCC must rebuild initrd/rootfs"
assert "sysroot/usr/lib/libc.a" in makefile.split("INITRD_TARGETS =", 1)[1].splitlines()[0], \
    "libc archive must be present before building initrd/rootfs"
assert "sysroot/lib/libc.a" in makefile.split("INITRD_TARGETS =", 1)[1].splitlines()[0], \
    "fallback libc archive must be included in initrd/rootfs dependencies"
assert "sysroot/lib/libc.a: sysroot/usr/lib/libc.a" in makefile, \
    "build must copy canonical libc.a to /lib for TinyCC -run"
assert (root / "sysroot/lib/libtcc1.a").is_file(), "libtcc1.a missing from sysroot"
assert (root / "sysroot/usr/lib/libc.a").is_file(), "canonical libc.a missing from sysroot"
assert (root / "sysroot/lib/libc.a").is_file(), "fallback /lib/libc.a missing from sysroot"
assert (root / "sysroot/usr/lib/libc.a").read_bytes() == (root / "sysroot/lib/libc.a").read_bytes(), \
    "/lib/libc.a must match the canonical /usr/lib/libc.a"
assert (root / "sysroot/bin/runmain.o").is_file(), "runmain.o missing from sysroot"

# The initrd is the bootstrap image; ensure the fallback was actually packed,
# not merely present in the source sysroot.
initrd = root / "pinex.initrd"
if initrd.is_file():
    data = initrd.read_bytes()
    off = 0
    names = set()
    while off + 110 <= len(data) and data[off:off + 6] == b"070701":
        h = data[off + 6:off + 110]
        fields = [int(h[i:i + 8], 16) for i in range(0, 104, 8)]
        file_size, name_size = fields[6], fields[11]
        name_start = off + 110
        name = data[name_start:name_start + name_size - 1].decode("utf-8", "replace")
        data_start = (name_start + name_size + 3) & ~3
        names.add(name)
        off = (data_start + file_size + 3) & ~3
        if name == "TRAILER!!!":
            break
    assert "lib/libc.a" in names, "initrd does not contain /lib/libc.a fallback"
print("TCC sysroot search-path regression: PASS")
