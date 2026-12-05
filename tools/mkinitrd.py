#!/usr/bin/env python3
import os, stat, struct, sys


def pad4(n):
    return (n + 3) & ~3

def add_entry(out, ino, path, mode, data):
    name = path.lstrip('/').encode() + b'\0'
    fields = [ino, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(name), 0]
    hdr = b'070701' + b''.join(f'{x:08x}'.encode() for x in fields)
    out += hdr
    out += name
    out += b'\0' * (pad4(len(out)) - len(out))
    out += data
    out += b'\0' * (pad4(len(out)) - len(out))

def main():
    if len(sys.argv) != 7:
        print('usage: mkinitrd.py OUT SYSROOT TEST_C CURSOR TCC_INCLUDES TCCDEFS', file=sys.stderr)
        return 2
    out_path, root, test_c, cursor, incdir, tccdefs = sys.argv[1:]
    entries = []
    dirs = set(['/'])
    for dp, dns, fns in os.walk(root):
        rel = os.path.relpath(dp, root)
        r = '/' if rel == '.' else '/' + rel.replace(os.sep, '/')
        dirs.add(r)
        for fn in fns:
            p = r.rstrip('/') + '/' + fn
            entries.append((p, os.path.join(dp, fn), False))
            cur = p.rsplit('/', 1)[0] or '/'
            while cur not in dirs:
                dirs.add(cur)
                if cur == '/': break
                cur = cur.rsplit('/', 1)[0] or '/'
    for p, src in [('/home/live/test.c', test_c), ('/gui/cursor.bmp', cursor)]:
        entries.append((p, src, False))
        cur = p.rsplit('/', 1)[0]
        while cur and cur not in dirs:
            dirs.add(cur); cur = cur.rsplit('/', 1)[0] or '/'
    for dp, _, fns in os.walk(incdir):
        rel = os.path.relpath(dp, incdir)
        base = '' if rel == '.' else rel.replace(os.sep, '/') + '/'
        dirs.add('/bin/include/' + rel.replace(os.sep, '/') if rel != '.' else '/bin/include')
        for fn in fns:
            entries.append(('/bin/include/' + base + fn, os.path.join(dp, fn), False))
    entries.append(('/bin/include/tccdefs.h', tccdefs, False))
    dirs.add('/bin/include')

    out = bytearray(); ino = 1
    for d in sorted(dirs):
        if d == '/': continue
        add_entry(out, ino, d, stat.S_IFDIR | 0o755, b''); ino += 1
    for p, src, _ in sorted(entries):
        with open(src, 'rb') as f: data = f.read()
        add_entry(out, ino, p, stat.S_IFREG | 0o755, data); ino += 1
    add_entry(out, 0, 'TRAILER!!!', 0, b'')
    with open(out_path, 'wb') as f: f.write(out)
    print(f'[INITRD] {out_path}: {len(out)} bytes')
    return 0

if __name__ == '__main__': raise SystemExit(main())
