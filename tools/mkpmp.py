#!/usr/bin/env python3
import os, struct, sys

MAGIC = b"070701"
PAD = lambda n: (n + 3) & ~3


def hdr(ino, mode, size, namesz):
    fields = [ino, mode, 0, 0, 1, 0, size, 0, 0, 0, 0, namesz, 0]
    return MAGIC + b"".join(f"{x:08x}".encode() for x in fields)


def add(out, ino, path, mode, data):
    name = path.encode() + b"\0"
    out += hdr(ino, mode, len(data), len(name))
    out += name
    out += b"\0" * (PAD(len(out)) - len(out))
    out += data
    out += b"\0" * (PAD(len(out)) - len(out))


def main():
    if len(sys.argv) < 8:
        print("usage: mkpmp.py OUT NAME VERSION ARCH DESCRIPTION DEPENDS SPEC...", file=sys.stderr)
        return 2
    out_path, name, version, arch, desc, depends = sys.argv[1:7]
    specs = sys.argv[7:]
    entries = []
    for spec in specs:
        if "=" not in spec:
            raise SystemExit(f"bad file spec: {spec}")
        src, dst = spec.split("=", 1)
        entries.append((src, dst))

    manifest = (
        "format=PMP1\n"
        f"name={name}\n"
        f"version={version}\n"
        f"arch={arch}\n"
        f"description={desc}\n"
        f"depends={depends}\n"
    ).encode()

    out = bytearray()
    ino = 1
    add(out, ino, "PMP/MANIFEST", 0o100644, manifest); ino += 1

    # Include required parent directories explicitly for deterministic extraction.
    dirs = set()
    for _, dst in entries:
        cur = os.path.dirname(dst.rstrip("/"))
        while cur and cur != "/":
            dirs.add(cur)
            cur = os.path.dirname(cur)
    for d in sorted(dirs, key=lambda x: (x.count("/"), x)):
        add(out, ino, d, 0o40755, b""); ino += 1

    for src, dst in entries:
        with open(src, "rb") as f:
            data = f.read()
        mode = os.stat(src).st_mode & 0o7777
        if os.path.isdir(src):
            mode |= 0o40000
            data = b""
        else:
            mode |= 0o100000
        add(out, ino, dst, mode, data)
        ino += 1

    add(out, 0, "TRAILER!!!", 0, b"")
    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(out)
    print(f"[PMP] {out_path}: {len(out)} bytes, package={name}-{version}-{arch}")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
