# Stage 10B — storage and USB controller fixes

This update addresses the boot-time page fault reported while running
`make run-fat32-usb`, and the missing second SATA disk in `make run-fat32`.

## Changes

- xHCI validates the PCI BAR (including 64-bit BARs), enables PCI memory
  decoding/bus mastering, maps the controller MMIO range, and verifies each
  page-table mapping before reading the first capability register. A bad or
  unmappable BAR now causes the controller probe to fail cleanly rather than
  dereferencing an unmapped `0xFFFF820000000000` address.
- MMIO virtual windows are separated: EHCI, xHCI, E1000, AHCI, and AC97 no
  longer reuse the same virtual addresses.
- xHCI DCBAA scratchpad entry zero now points to a DMA-visible physical array
  of scratchpad buffer addresses. Scratchpad count extraction uses both
  fields in HCSPARAMS2.
- USB controller selection prefers xHCI when present, which is the controller
  used by the QEMU `qemu-xhci` test target.
- xHCI bulk storage transfers use their own bulk IN and bulk OUT endpoint
  rings. SCSI READ10/WRITE10 and BOT completion checks remain covered by the
  host regression tests.
- AHCI now scans all implemented ports and registers up to eight independent
  ATA disks as `hda`, `hdb`, and so on. Each device has its own command list,
  received FIS area, command table, DMA buffer, and block-device context.

## Tests performed for this update

- `make host-tests` — passed, including ext2 and FAT32/VFAT persistent-write
  regression tests and the storage/USB source checks.
- `make -B` for the modified USB, AHCI, and AC97 driver objects followed by
  `make kernel.bin USB_DEBUG=1` — passed; `kernel.bin` linked successfully.
- `make fat32-test-image` — passed; `blkid -p pinex-fat32-test.img` identified
  the image as `TYPE="vfat"`.
- `make rootfs-check` — structural ext2 compatibility checks passed. The
  current build environment does not have `e2fsck` or `debugfs`, so those
  external-tool checks were skipped.

## Runtime validation still required

The current build environment does not include NASM, QEMU, OVMF, or xorriso,
so a fresh ISO boot and physical USB device could not be exercised here.
Run the following on an Arch Linux host with the project's build dependencies:

```sh
make run-fat32
```

Expected block devices include `hda` (root ext2) and `hdb` (FAT32 test disk).

```sh
make run-fat32-usb
```

Expected block devices include `hda` (root ext2) and `sda` (USB FAT32 test
volume), assuming xHCI initialization and USB Mass Storage enumeration succeed.

In Pinex, inspect with `blkid`, then mount the device shown as FAT32:

```sh
mount hdb /mnt fat32
# or, for the USB target:
mount sda /mnt fat32
```

Create a file using a root shell if required by directory permissions, then
run `sync` and `umount` before inspecting the image from the host.
