# Pinex Stage 8 — VM completion pass

Date: 2026-11-27

## What was tightened

- `paging_map_page()` now checks each page-table allocation before descending,
  so an allocation failure cannot turn into a NULL table dereference. Existing
  intermediate entries are upgraded with the required USER/WRITE permissions;
  a large-page entry is not mistaken for a lower-level page table.
- `fork_share_page()` verifies that the child's PTE was actually installed.
  If page-table allocation fails, it releases the temporary frame reference
  and restores the parent's original PTE permissions before reporting failure.
- `vmtest` now uses three anonymous pages. Two pages are present before fork;
  the third remains lazy and verifies that the child inherits the VM-region
  metadata and gets an independent zero-filled page on first access.
- The guest test verifies both child-side COW copies, parent/child isolation,
  the single-reference COW promotion path after the child is reaped, and
  successful `munmap()`.
- The physical allocator host test also exercises contiguous allocation over
  a fragmented bitmap, ensuring that a short free run is skipped and reserved
  frames are not overwritten.
- The x86_64 exception return path discards the normalized vector/error pair
  before `iretq`; a disassembly/source regression protects this contract.

## Checks completed in the build workspace

- `make host-tests` — PASS.
- `make kernel/core/syscall.o arch/x86_64/core/paging.o sysroot/bin/vmtest` — PASS.
- `make kernel.bin` — PASS; linked kernel includes the exception return-frame
  cleanup (`add rsp, 0x10` before `iretq`).
- `make pinex.initrd` — PASS; includes the rebuilt `/bin/vmtest`.
- `make pinex-root.img` — PASS.

A live QEMU execution of `vmtest` is still required on the target machine. The
expected successful final line is:

```text
vmtest: PASS: lazy zero-fill, inherited lazy mapping, fork COW isolation
```

Then verify the TinyCC smoke test separately (`tcc -run test.c`); it is not a
VM regression, but remains a useful userspace integration check.
