#!/usr/bin/env python3
"""Source-level guards for AHCI bring-up and legacy ATA compatibility."""
from pathlib import Path

root = Path(__file__).resolve().parents[1]
ahci = (root / "arch/x86_64/drivers/system/ahci.c").read_text()

assert '#define ATA_CMD_READ_DMA          0xC8' in ahci
assert '#define ATA_CMD_WRITE_DMA         0xCA' in ahci
assert '#define GHC_HR (1u << 0)' in ahci, \
    'AHCI HBA Reset is bit 0 (bit 1 is interrupt enable)'
assert '#define GHC_IE (1u << 1)' in ahci
assert 'if (ctx->lba48)' in ahci
assert 'fis->command = write ? ATA_CMD_WRITE_DMA : ATA_CMD_READ_DMA;' in ahci
assert 'ctx->sectors = (u32)id[60] | ((u32)id[61] << 16);' in ahci
assert 'ahci_log_reg("CAP before enable"' in ahci
assert 'ahci_log_reg("GHC before enable"' in ahci
assert 'ahci_log_reg("PI before enable"' in ahci
assert 'ahci_log_reg("PI", pi);' in ahci
assert 'SSTS=0x' in ahci and 'SIG=0x' in ahci and 'TFD=0x' in ahci
assert 'GHC stuck in reset' in ahci
assert 'HBA reports no implemented ports (PI=0)' in ahci
assert 'A_REG(AHCI_GHC) |= GHC_HR' not in ahci, \
    'AHCI initialization must not force a global reset during firmware hand-off'
assert 'ahci_register_block' in ahci
assert 'for (int port = 0; port < 32 && g_ahci_count < AHCI_MAX_DRIVES; port++)' in ahci

print('AHCI source regression: PASS (MMIO diagnostics, no forced HBA reset, LBA28+LBA48, multi-port registration)')
