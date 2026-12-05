
#include "pci.h"
#include "../../drivers/video/vga.h"
#include "../../include/io.h"
#include "../../include/string.h"

u32 pci_read_config(u8 bus, u8 dev, u8 func, u8 reg) {
    
    
    
    
    
    
    
    
    u32 address = (1u << 31) |           
                  (bus << 16) |         
                  (dev << 11) |         
                  (func << 8)  |       
                  (reg & 0xFC);        
    
    outl(PCI_CONFIG_ADDRESS, address);
    return inl(PCI_CONFIG_DATA);
}

void pci_write_config(u8 bus, u8 dev, u8 func, u8 reg, u32 value) {
    u32 address = (1u << 31) |
                  (bus << 16) |
                  (dev << 11) |
                  (func << 8)  |
                  (reg & 0xFC);
    
    outl(PCI_CONFIG_ADDRESS, address);
    outl(PCI_CONFIG_DATA, value);
}

static bool pci_get_device(u8 bus, u8 dev, u8 func, u16 *vendor, u16 *device) {
    u32 val = pci_read_config(bus, dev, func, PCI_REG_VENDOR_ID);
    *vendor = val & 0xFFFF;
    *device = (val >> 16) & 0xFFFF;
    
    
    if (*vendor == 0xFFFF || *vendor == 0x0000) return false;
    return true;
}

static void pci_get_class(u8 bus, u8 dev, u8 func, u8 *class, u8 *subclass, u8 *progif) {
    u32 val = pci_read_config(bus, dev, func, PCI_REG_REVISION);
    *progif = (val >> 8) & 0xFF;
    *subclass = (val >> 16) & 0xFF;
    *class = (val >> 24) & 0xFF;
}

static u32 pci_read_bar(u8 bus, u8 dev, u8 func, int bar_num) {
    if (bar_num < 0 || bar_num >= 6) return 0;
    u8 reg = PCI_REG_BAR0 + (bar_num * 4);
    return pci_read_config(bus, dev, func, reg);
}

int pci_scan(pci_device_t *devices, int max_devices) {
    if (!devices || max_devices <= 0)
        return 0;

    int found = 0;

    /* Use a wider loop counter: with u8, bus < 256 is always true and
     * the counter wraps from 255 back to 0.  Scan the complete PCI
     * configuration space, but stop as soon as the caller's buffer fills. */
    for (u16 bus_index = 0; bus_index < 256 && found < max_devices; ++bus_index) {
        u8 bus = (u8)bus_index;
        for (u8 dev = 0; dev < 32 && found < max_devices; ++dev) {
            u16 vendor, device;
            if (!pci_get_device(bus, dev, 0, &vendor, &device))
                continue;

            u32 header = pci_read_config(bus, dev, 0, PCI_REG_HEADER);
            int max_func = (header & 0x00800000u) ? 8 : 1;

            for (u8 func = 0; func < max_func && found < max_devices; ++func) {
                if (!pci_get_device(bus, dev, func, &vendor, &device))
                    continue;

                pci_device_t *d = &devices[found];
                d->bus = bus;
                d->dev = dev;
                d->func = func;
                d->vendor_id = vendor;
                d->device_id = device;
                pci_get_class(bus, dev, func, &d->class_code, &d->subclass, &d->prog_if);

                for (int i = 0; i < 6; ++i)
                    d->bar[i] = pci_read_bar(bus, dev, func, i);

                d->irq_line = (u8)(pci_read_config(bus, dev, func, PCI_REG_INTR_LINE) & 0xFFu);
                d->valid = true;
                ++found;
            }
        }
    }

    return found;
}

static const char* pci_class_name(u8 class) {
    switch (class) {
        case PCI_CLASS_UNKNOWN:     return "Unknown";
        case PCI_CLASS_MASS_STORAGE: return "Mass Storage";
        case PCI_CLASS_NETWORK:     return "Network";
        case PCI_CLASS_DISPLAY:     return "Display";
        case PCI_CLASS_MULTIMEDIA:  return "Multimedia";
        case PCI_CLASS_MEMORY:      return "Memory";
        case PCI_CLASS_BRIDGE:      return "Bridge";
        case PCI_CLASS_SIMPLE_COMM: return "Simple Comm";
        case PCI_CLASS_BASE_PERIPH: return "Base Periph";
        case PCI_CLASS_INPUT:       return "Input";
        case PCI_CLASS_SERIAL_BUS:  return "Serial Bus";
        case PCI_CLASS_WIRELESS:    return "Wireless";
        case PCI_CLASS_CRYPTO:      return "Crypto";
        default: return "Other";
    }
}

void pci_dump_devices(pci_device_t *devices, int count) {
    if (count == 0) {
        vga_putln("  No PCI devices found", ATTR_DEFAULT);
        return;
    }
    
    vga_putln("  Bus Dev Fun Vendor:Device  Class", ATTR_DEFAULT);
    vga_putln("  --- --- --- --------------- -----", ATTR_DEFAULT);
    
    for (int i = 0; i < count; i++) {
        pci_device_t *d = &devices[i];
        if (!d->valid) continue;
        
        char buf[32];
        
        vga_puts("  ", ATTR_DEFAULT);
        
        
        ku64_to_hex(d->bus, buf);
        vga_puts(buf, ATTR_DEFAULT);
        vga_putc(' ', ATTR_DEFAULT);
        
        
        ku64_to_hex(d->dev, buf);
        vga_puts(buf, ATTR_DEFAULT);
        vga_putc(' ', ATTR_DEFAULT);
        
        
        ku64_to_hex(d->func, buf);
        vga_puts(buf, ATTR_DEFAULT);
        vga_putc(' ', ATTR_DEFAULT);
        
        
        ku64_to_hex(d->vendor_id, buf);
        vga_puts(buf, ATTR_DEFAULT);
        vga_putc(':', ATTR_DEFAULT);
        ku64_to_hex(d->device_id, buf);
        vga_puts(buf, ATTR_DEFAULT);
        vga_puts("  ", ATTR_DEFAULT);
        
        
        vga_puts(pci_class_name(d->class_code), ATTR_DEFAULT);
        
        
        if (d->class_code == PCI_CLASS_NETWORK) {
            vga_puts(" (Network card)", ATTR_DEFAULT);
        } else if (d->class_code == PCI_CLASS_DISPLAY) {
            vga_puts(" (GPU)", ATTR_DEFAULT);
        } else if (d->vendor_id == 0x8086) {
            vga_puts(" (Intel)", ATTR_DEFAULT);
        }
        
        vga_putln("", ATTR_DEFAULT);
    }
}

void pci_init(void) {
    vga_putln("[PCI] Scanning bus...", ATTR_DEFAULT);
    
    static pci_device_t devices[PCI_SCAN_MAX_DEVICES];
    kmemset(devices, 0, sizeof(devices));
    
    int count = pci_scan(devices, PCI_SCAN_MAX_DEVICES);
    
    vga_puts("  Found ", ATTR_DEFAULT);
    char buf[8];
    ku64_to_dec(count, buf);
    vga_puts(buf, ATTR_DEFAULT);
    vga_putln(" device(s)", ATTR_DEFAULT);
    
    pci_dump_devices(devices, count);
}
