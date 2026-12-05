
#ifndef PCI_H
#define PCI_H

#include "types.h"

#define PCI_CONFIG_ADDRESS  0xCF8
#define PCI_SCAN_MAX_DEVICES 256
#define PCI_CONFIG_DATA     0xCFC

#define PCI_REG_VENDOR_ID  0x00
#define PCI_REG_DEVICE_ID  0x02
#define PCI_REG_COMMAND    0x04
#define PCI_REG_STATUS     0x06
#define PCI_REG_REVISION   0x08
#define PCI_REG_PROG_IF    0x09
#define PCI_REG_SUBCLASS   0x0A
#define PCI_REG_CLASS      0x0B
#define PCI_REG_HEADER     0x0E
#define PCI_REG_BAR0       0x10
#define PCI_REG_BAR1       0x14
#define PCI_REG_BAR2       0x18
#define PCI_REG_BAR3       0x1C
#define PCI_REG_BAR4       0x20
#define PCI_REG_BAR5       0x24
#define PCI_REG_INTR_LINE  0x3C

#define PCI_CLASS_UNKNOWN    0x00
#define PCI_CLASS_MASS_STORAGE 0x01
#define PCI_CLASS_NETWORK    0x02
#define PCI_CLASS_DISPLAY    0x03
#define PCI_CLASS_MULTIMEDIA 0x04
#define PCI_CLASS_MEMORY     0x05
#define PCI_CLASS_BRIDGE     0x06
#define PCI_CLASS_SIMPLE_COMM 0x07
#define PCI_CLASS_BASE_PERIPH 0x08
#define PCI_CLASS_INPUT      0x09
#define PCI_CLASS_DOCKING    0x0A
#define PCI_CLASS_PROCESSOR  0x0B
#define PCI_CLASS_SERIAL_BUS 0x0C
#define PCI_CLASS_WIRELESS   0x0D
#define PCI_CLASS_SATELLITE  0x0E
#define PCI_CLASS_CRYPTO     0x0F
#define PCI_CLASS_DSP        0x10
#define PCI_CLASS_MEM_DEVICE 0x11

typedef struct {
    u8 bus, dev, func;
    u16 vendor_id;
    u16 device_id;
    u8 class_code;
    u8 subclass;
    u8 prog_if;
    u32 bar[6];
    u8 irq_line;
    bool valid;
} pci_device_t;

void pci_init(void);
int  pci_scan(pci_device_t *devices, int max_devices);
void pci_dump_devices(pci_device_t *devices, int count);

u32 pci_read_config(u8 bus, u8 dev, u8 func, u8 reg);
void pci_write_config(u8 bus, u8 dev, u8 func, u8 reg, u32 value);

#endif
