# Pinex Stage 8 — COW, demand paging, and TinyCC runtime paths

## Changes

- `fork()` shares RAM-backed user pages instead of eagerly copying every 4 KiB
  page. Writable mappings are converted to read-only `PAGE_COW` mappings in
  parent and child; the page-fault handler copies on the first write.
- The physical allocator tracks frame references and only returns a page to
  the free bitmap after the final mapping drops its reference.
- `MAP_PRIVATE | MAP_ANONYMOUS` mappings are registered lazily. Their pages are
  allocated and zeroed on the first user-mode page fault. `munmap()` removes
  pages and updates/splits lazy-region metadata.
- Kernel `copy_to_user()` respects read-only and COW mappings instead of
  bypassing COW by writing through the HHDM alias.
- TinyCC library search paths now include `/lib` and `/usr/lib`, where Pinex
  installs `libtcc1.a` and `libc.a`. Make tracks `/bin/tcc` and `/usr/lib/libc.a`
  as initrd/rootfs inputs so the new compiler and runtime are included.

## Scope and limitations

This is the first COW/demand-paging slice, not a complete VM subsystem. ELF
segments, initial stacks, `brk()`, file-backed mappings, and shared-anonymous
mapping semantics are still eager/incomplete. User-mode page faults outside a
registered lazy mapping or a valid COW mapping still take the existing fatal
exception path. User virtual huge pages are not supported by the `fork()` path;
`fork()` now fails instead of incorrectly truncating such a mapping to 4 KiB.

## Tests

Run `make host-tests`. The suite includes physical page reference accounting,
source-level COW/lazy-map wiring checks, and TCC sysroot path guards. These do
not replace live tests in QEMU.

In Pinex, after rebuilding via `make run`, test `tcc -run` with a small source:

```c
#include <stdio.h>
int main(void) {
    puts("TCC -run works");
    return 0;
}
```

Then test the memory path with a program that `mmap()`s private anonymous
memory, writes a value, forks, changes the value in the child, and confirms the
parent still sees its original value. Also check that an untouched mmap starts
zero-filled and that `munmap()` followed by a new mapping does not retain old
contents.

## Guest-side VM regression

The `/bin/vmtest` utility is included in the image. Run it in Pinex:

```sh
vmtest
```

It checks that anonymous private mappings are initially zero-filled, tests a
first-touch write on a second page, then forks and writes distinct values in
the child. The parent must retain its original values after the child exits.
A successful run ends with:

```text
vmtest: PASS: lazy zero-fill + fork COW isolation
```

The Stage 8 work also corrects the `syscall6` frame decoder: syscall argument 4
is passed in `r10`, whose saved slot is `frame[9]`. Reading it from `rcx`
corrupted `mmap` flags and other syscalls with four or more arguments.

## TinyCC smoke test

After `make run`, test the bundled `/bin/tcc` with:

```sh
cat > /tmp/tcc-test.c <<'EOF_C'
#include <stdio.h>
int main(void) {
    puts("TCC -run works");
    return 0;
}
EOF_C
tcc -run /tmp/tcc-test.c
```

Expected output is `TCC -run works`. If the test source is already available as
`test.c`, simply run `tcc -run test.c`.
