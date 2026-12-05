# Pinex
Operating system for x86_64 and aarch64 architecture.
Copyright (c) 2026 annotte.

## Stage 7 follow-up: shell history and append I/O

- `acsh` accepts both the PS/2 special key values (`0x81`/`0x82`) and serial-terminal ANSI arrow sequences (`ESC [ A/B`).
- Up selects the newest command first, then walks backward. Down walks forward and restores the unfinished input line when leaving history. Editing a recalled command leaves history-browsing mode.
- VGA ANSI `CSI 2 K` now erases the full current line, which is required for reliable prompt/input redraw.
- VFS honors `O_APPEND` on each write. This prevents append-only indexes such as `/home/live/.pmp/installed/index` from being overwritten at offset zero.
- Regression coverage: `make host-tests` includes shell history navigation and an `O_APPEND` source guard.

## Stage 8 — virtual memory and COW

- `STAGE8_COW_DEMAND_TCC.md` describes the original COW, lazy anonymous
  `mmap()`, `vmtest`, and TinyCC integration.
- `STAGE8_VM_COMPLETION.md` records the follow-up hardening, expanded guest
  regression, and build/host-test results.

## Stage 9 — persistent storage

- `STAGE9A_BLOCK_WRITE_FLUSH.md` documents block-device write/flush support.
- `STAGE9B_STORAGE_MANAGEMENT.md` documents `blkid`, `mount`, `umount`, and
  `sync`.
- `STAGE9C_WRITABLE_FILESYSTEMS.md` documents native Pinex read-write volumes,
  safety gates, current size/feature limits, and guest remount testing.
