# Stage 9C boot fix: writable initrd population

## Symptom

The kernel initialized memory and devices, but did not print `init: started` or launch `acsh`. The boot log reported:

```text
[INITRD] external initrd mount failed
```

The external ext2 disk was still detected and mounted at `/usr`; that did not provide `/sbin/init`, which is part of the initrd bootstrap tree.

## Root cause

The Stage 9C VFS change began enforcing the access mode passed to `vfs_open()` in `vfs_write()`. The initrd CPIO loader created each in-memory file with `vfs_touch()`, opened it using `vfs_open(path, 0)` (`O_RDONLY`), and then wrote its archive payload. The VFS correctly rejected that write with `VFS_ERR_PERM`, aborting initrd mounting at the first non-empty file.

## Fix

`kernel/core/initrd.c` now opens files with `vfs_open(path, 1)` (`O_WRONLY`) before copying CPIO payload bytes. The kernel also prints the initrd mount return code and reports an `/sbin/init` ELF-load or process-creation failure instead of silently entering the final halt loop.

## Regression coverage

`tests/test_initrd_write.c` compiles the real CPIO parser against a small VFS test double which enforces read/write descriptor modes. It checks that `/sbin/init` is populated using a writable descriptor and that the payload survives intact.

Run:

```sh
make host-tests
make -j2 kernel.bin pinex.initrd pinex-root.img
make run
```

Expected boot messages include:

```text
[INITRD] userspace loaded from external initrd
init: started
Welcome to acsh!
```
