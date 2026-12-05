#!/usr/bin/env python3
from pathlib import Path
import re

root = Path(__file__).resolve().parents[1]
pci_h = (root / "arch/x86_64/drivers/system/pci.h").read_text()
pci_c = (root / "arch/x86_64/drivers/system/pci.c").read_text()
usb = (root / "arch/x86_64/drivers/usb/usb_core.c").read_text()
ahci = (root / "arch/x86_64/drivers/system/ahci.c").read_text()

assert re.search(r"#define\s+PCI_SCAN_MAX_DEVICES\s+256\b", pci_h), \
    "PCI scan capacity must cover more than the old 32-device cap"
assert "for (u16 bus_index = 0; bus_index < 256" in pci_c, \
    "PCI bus loop must use a counter wider than u8"
assert "for (u8 bus = 0; bus < 256" not in pci_c, \
    "u8 bus counter wraps forever at 255"
assert "(1u << 31)" in pci_c, \
    "PCI configuration enable bit should use an unsigned shift"
assert "pci_scan(pci_devices, PCI_SCAN_MAX_DEVICES)" in usb, \
    "USB controller scan must use the full PCI scan capacity"
assert "pci_scan(pci_devices, PCI_SCAN_MAX_DEVICES)" in ahci, \
    "AHCI controller scan must use the full PCI scan capacity"
for rel in [
    "arch/x86_64/drivers/net/e1000.c",
    "arch/x86_64/drivers/system/ac97.c",
]:
    source = (root / rel).read_text()
    assert "pci_scan(devs, PCI_SCAN_MAX_DEVICES)" in source, \
        f"{rel} must use the shared PCI scan capacity"

print("PCI scan source regression: PASS (8-bit bus wrap fixed, 256-device scan used by PCI drivers)")
