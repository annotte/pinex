#!/usr/bin/env python3
from pathlib import Path

root = Path(__file__).resolve().parents[1]
usb = (root / "arch/x86_64/drivers/usb/usb_msd.c").read_text()
usb_core = (root / "arch/x86_64/drivers/usb/usb_core.c").read_text()
xhci = (root / "arch/x86_64/drivers/usb/xhci.c").read_text()
xhci_h = (root / "arch/x86_64/drivers/usb/xhci.h").read_text()
fat32 = (root / "kernel/fs/fat32.c").read_text()
ahci = (root / "arch/x86_64/drivers/system/ahci.c").read_text()
part = (root / "arch/x86_64/drivers/system/partition.c").read_text()
vfs = (root / "kernel/fs/vfs.c").read_text()
syscall = (root / "kernel/core/syscall.c").read_text()
abi = (root / "include/pinex/syscall.h").read_text()
makefile = (root / "Makefile").read_text()

checks = {
    "USB READ10 and WRITE10 use shared big-endian CDB builder":
        "scsi_rw10_init(&cmd, SCSI_CMD_READ10" in usb and
        "scsi_rw10_init(&cmd, SCSI_CMD_WRITE10" in usb,
    "USB block adapter reports zero on full transfer":
        "usb_msd_read((u32)sector, count, buffer) == (int)count ? 0 : -1" in usb and
        "usb_msd_write((u32)sector, count, buffer) == (int)count ? 0 : -1" in usb,
    "USB BOT validates matching CSW tag and residue":
        "csw.dCSWTag != cbw.dCBWTag" in usb and
        "csw.dCSWDataResidue != 0" in usb,
    "USB synchronize-cache command is wired":
        "SCSI_CMD_SYNCHRONIZE_CACHE10" in usb and
        "usb_block_ioctl" in usb and "BLOCK_IOCTL_FLUSH" in usb,
    "USB BOT accepts only SCSI transparent bulk-only interfaces":
        "USB_MSD_SUBCLASS_SCSI" in usb and
        "USB_MSD_PROTOCOL_BULK_ONLY" in usb and
        "dev->ep_in.bmAttributes" in usb and "dev->ep_out.bmAttributes" in usb,
    "USB bulk data chunks fit the xHCI DMA page":
        "USB_MSD_MAX_TRANSFER_BLOCKS 8u" in usb and
        "chunk > USB_MSD_MAX_TRANSFER_BLOCKS" in usb,
    "xHCI configures separate bulk IN and OUT endpoint rings":
        "xhci_configure_bulk_eps" in xhci and
        "XHCI_EP_TYPE_BULK_IN" in xhci and "XHCI_EP_TYPE_BULK_OUT" in xhci and
        "bulk_in_tr" in xhci and "bulk_out_tr" in xhci,
    "xHCI routes bulk storage endpoints through bulk TDs":
        "xhci_bulk_endpoint_transfer(dev, ep, data, len)" in xhci and
        "XHCI_TRB_TYPE(XHCI_TRB_NORMAL)" in xhci,
    "USB MSD initialization runs once after enumeration":
        "usb_msd_init();" not in usb_core,
    "FAT32 exposes writable VFS operations":
        ".write = fat32_file_write" in fat32 and
        ".create = fat32_create" in fat32 and ".mkdir = fat32_mkdir" in fat32 and
        ".unlink = fat32_unlink" in fat32 and ".truncate = fat32_truncate" in fat32,
    "FAT32 updates both mirrored FATs and FSInfo":
        "fs->mirrored_fats ? fs->fats : 1u" in fat32 and
        "fsinfo_update(fs)" in fat32,
    "AHCI flush-cache command checks IDENTIFY validity bits":
        "(id[83] & 0xC000u) == 0x4000u" in ahci and
        "ctx->flush_cmd = 0xEA" in ahci and "ctx->flush_cmd = 0xE7" in ahci and
        "if (!ctx->flush_cmd) return 0" in ahci and
        "ahci_block_ioctl" in ahci and "BLOCK_IOCTL_FLUSH" in ahci,
    "AHCI scans and registers multiple independent SATA ports":
        "for (int port = 0; port < 32 && g_ahci_count < AHCI_MAX_DRIVES; port++)" in ahci and
        "ctx->port = port" in ahci and "ctx->bdev.private = ctx" in ahci and
        "ctx->name[2] = (char)('a' + g_ahci_count)" in ahci and
        "for (int i = 0; i < g_ahci_count; i++)" in ahci,
    "xHCI checks PCI BAR and verifies its MMIO page mappings":
        "if (!bar0 || (bar0 & 1u))" in xhci and
        "xhci_map_mmio(mmio_page) < 0" in xhci and
        "paging_virt_to_phys(cr3, vaddr) != paddr" in xhci,
    "xHCI scratchpad count combines Hi and Lo fields in spec order":
        "((((n) >> 27) & 0x1F) << 5) | (((n) >> 21) & 0x1F)" in xhci_h,
    "xHCI scratchpad array is DMA-physical in DCBAA":
        "xp->scratchpad_array_phys = xhci_alloc_dma(&sp_array_virt)" in xhci and
        "xp->dcbaa[0] = xp->scratchpad_array_phys" in xhci,
    "USB probe prefers the xHCI controller carrying modern USB devices":
        "Prefer xHCI when present" in usb_core and
        usb_core.index("xhci_probe(&g_usb_hci") < usb_core.index("ehci_probe(&g_usb_hci"),
    "partition flush forwards to parent disk":
        "static int part_ioctl" in part and "block_ioctl(p->parent, cmd, arg)" in part,
    "VFS sync flushes each physical block device once":
        "int vfs_sync_block_devices(void)" in vfs and
        "dev->parent" in vfs and "block_ioctl(dev, BLOCK_IOCTL_FLUSH, NULL)" in vfs,
    "storage sync syscall is present":
        "#define SYS_STORAGE_SYNC   80" in abi and "case SYS_STORAGE_SYNC" in syscall,
    "sync utility is part of userspace build":
        "USR_BINS :=" in makefile and "vmtest sync" in makefile,
}

failed = [name for name, ok in checks.items() if not ok]
for name, ok in checks.items():
    print(("PASS: " if ok else "FAIL: ") + name)
if failed:
    raise SystemExit(1)
print("test_storage_write_source: PASS")
