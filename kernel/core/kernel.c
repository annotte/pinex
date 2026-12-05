#include <vga.h>
#include <keyboard.h>
#include <timer.h>
#include <rtc.h>
#include <block.h>
#include <partition.h>
#include <fat32.h>
#include <iso9660.h>
#include <vfs.h>
#include <ext2.h>
#include <io.h>
#include <types.h>
#include <version.h>
#include <mm.h>
#include <interrupts.h>
#include <tty.h>
#include <process.h>
#include <syscall.h>
#include <gdt.h>
#include <elf.h>
#include <paging.h>
#include <string.h>
#include <usb_hci.h>
#include <uhci.h>
#include "ahci.h"
#include "../dev/device_manager.h"
#include "smp.h"
#include <boot.h>

int ioapic_init(u64 pml4_phys);
int lapic_init(u64 pml4_phys);
void lapic_disable(void);
extern int lapic_ok;

#include "initrd.h"
#include <block.h>
#include <device_manager.h>
#include <ext2.h>
#include <fat32.h>
#include <iso9660.h>
#include <users.h>
#include <pci.h>
#include <net.h>
#include <limine.h>
#include <font_data.h>
#include <stdint.h>
#include <mouse.h>
#include <ac97.h>
extern volatile u64 tick_count;
extern void _start(void);

__attribute__((used, section(".limine_requests_start")))
static volatile uint64_t limine_requests_start_marker[4] = {
    0xf6b8f4b39de7d1aeULL, 0xfab91a6940fcb9cfULL,
    0x785c6ed015d3e316ULL, 0x181e920a7852b9d9ULL
};

__attribute__((used, section(".limine_requests")))
static volatile uint64_t limine_base_revision[3] = {
    0xf9562b2d5c95a6c8ULL, 0x6a7b384944536bdcULL, 5ULL
};

__attribute__((used, section(".limine_requests_end")))
static volatile uint64_t limine_requests_end_marker[2] = {
    0xadc0e0531bb10d03ULL, 0x9572709f31764c62ULL
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_stack_size_request stack_size_request = {
    .id = LIMINE_STACK_SIZE_REQUEST,
    .revision = 0,
    .response = NULL,
    .stack_size = 65536
};

static int mount_userspace_disk(void) {
    static const char *names[] = { "hda", "sda", "vda", "nvme0n1" };
    for (unsigned i = 0; i < sizeof(names)/sizeof(names[0]); ++i) {
        struct block_device *dev = block_get(names[i]);
        if (!dev || dev->parent || dev->sector_count == 0) continue;
        char fsname[16];
        int type = device_manager_detect_fs(dev, fsname, sizeof(fsname));
        struct vfs_fs_ops *ops = NULL;
        if (type == DEVICE_FS_EXT2) ops = &ext2_fs_ops;
        else if (type == DEVICE_FS_FAT32) ops = &fat32_fs_ops;
        else if (type == DEVICE_FS_ISO9660) ops = &iso9660_fs_ops;
        if (!ops) continue;
        int r = vfs_mount_fs(dev->name, "/usr", ops);
        if (r == VFS_OK) {
            vga_puts("  [ROOTFS] ", ATTR_DEFAULT);
            vga_puts(dev->name, ATTR_DEFAULT);
            vga_puts(" -> /usr (", ATTR_DEFAULT);
            vga_puts(fsname, ATTR_DEFAULT);
            vga_putln(")", ATTR_DEFAULT);
            return 0;
        }
    }
    vga_putln("  [ROOTFS] no external userspace filesystem; using initrd /bin", ATTR_DEFAULT);
    return -1;
}

__attribute__((used, section(".limine_requests")))
static volatile struct limine_entry_point_request entry_point_request = {
    .id = LIMINE_ENTRY_POINT_REQUEST,
    .revision = 0,
    .response = NULL,
    .entry = _start
};

void kernel_main(void) {
    boot_init();

    if (boot_has_framebuffer()) {
        boot_framebuffer_t bfb;
        boot_get_framebuffer(&bfb);
        framebuffer_info_t info = { 0 };
        info.address = bfb.address;
        info.pitch   = bfb.pitch;
        info.width   = bfb.width;
        info.height  = bfb.height;
        info.bpp     = bfb.bpp;
        info.type    = bfb.memory_model;
        vga_set_framebuffer(&info);
    }
    vga_init();
    vga_clear();
    kbd_init();
    g_hhdm_offset = boot_hhdm_offset();

    mm_init(boot_get_memmap());
    device_manager_init();
    vfs_init();
    vfs_mkdir("/bin");
    vfs_mkdir("/sbin");
    vfs_mkdir("/lib");
    vfs_mkdir("/usr");
    vfs_mkdir("/etc");
    vfs_mkdir("/home");
    vfs_mkdir("/home/live");
    vfs_mkdir("/gui");
    vfs_mkdir("/tmp");

    const void *initrd_image = NULL;
    u64 initrd_size = 0;
    if (boot_get_initrd(&initrd_image, &initrd_size) == 0) {
        int initrd_rc = initrd_mount(initrd_image, initrd_size);
        if (initrd_rc == VFS_OK) {
            vga_putln("  [INITRD] userspace loaded from external initrd", ATTR_DEFAULT);
        } else {
            vga_puts("  [INITRD] external initrd mount failed rc=", ATTR_DEFAULT);
            vga_put_hex((u64)(u32)initrd_rc, ATTR_DEFAULT);
            vga_putln("", ATTR_DEFAULT);
        }
    } else {
        vga_putln("  [INITRD] no external initrd supplied", ATTR_DEFAULT);
    }

    gdt_init();
    process_init();
    users_init();
    syscall_init();
    font_init_braille();

    idt_init();
    vga_putln("  [OK] IDT", ATTR_DEFAULT);
    PIC_remap(0x20, 0x28);
    vga_putln("  [OK] PIC_remap done", ATTR_DEFAULT);
    PIC_mask_all();
    vga_putln("  [OK] PIC_mask_all done", ATTR_DEFAULT);

    u64 cr3 = paging_get_cr3();
    {
        u32 a, b, c, d;
        __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1), "c"(0));
        int x2apic_cpuid = (c >> 21) & 1;
        vga_puts("  [KERN] x2APIC CPUID=", ATTR_DEFAULT);
        vga_put_hex(x2apic_cpuid, ATTR_DEFAULT);
        vga_putln("", ATTR_DEFAULT);

        int io_ok = lapic_init(cr3);
        int lap_ok = ioapic_init(cr3);

        if (io_ok && lap_ok) {
            vga_putln("  [KERN] APIC mode: LAPIC+IOAPIC enabled", ATTR_DEFAULT);
        } else {
            lapic_disable();
            vga_putln("  [KERN] APIC init failed, PIC fallback", ATTR_DEFAULT);
        }
    }

    timer_init(1000);
    vga_putln("  [OK] timer_init done", ATTR_DEFAULT);
    PIC_unmask_irq(0);
    vga_putln("  [OK] PIC_unmask IRQ0 done (IRQ1/KBD stays masked: polled)", ATTR_DEFAULT);
    PIC_unmask_irq(12);
    vga_putln("  [OK] PIC_unmask IRQ12 done (PS/2 mouse, IRQ-driven)", ATTR_DEFAULT);
    sti();
    vga_putln("  [OK] interrupts enabled (sti)", ATTR_DEFAULT);
    mouse_drain();
    vga_putln("  [OK] mouse FIFO drained, resync", ATTR_DEFAULT);

    rtc_init();
    vga_putln("  [OK] RTC", ATTR_DEFAULT);

    if (usb_init() == 0) {
        usb_msd_init();
        usb_msd_register_block();
    }

    if (ahci_init() == 0) {
        ahci_register_block();
    }

    device_manager_request_partition_scan();
    vga_putln("  [STORAGE] Block devices ready; partition scan deferred", ATTR_DEFAULT);
    mount_userspace_disk();

    smp_init();

    net_init();

    ac97_init();

    __asm__ volatile("cli");
    mouse_init();
    __asm__ volatile("sti");
    mouse_drain();

    u64 entry, rsp, pml4;
    pml4 = paging_create_pml4();

    int init_load_rc = elf_load_path("/sbin/init", pml4, &entry, &rsp);
    if (init_load_rc == 0) {
        rsp -= 8; *(u64*)PHYS_TO_VIRT(paging_virt_to_phys(pml4, rsp)) = 0;
        rsp -= 8; *(u64*)PHYS_TO_VIRT(paging_virt_to_phys(pml4, rsp)) = 0;
        int pid = process_create_user("init", entry, rsp, pml4);
        if (pid > 0) {
            process_set_current_index(pid);
            process_t *init_proc = process_get_current();
            if (init_proc) {
                gdt_set_tss_rsp0(init_proc->kernel_rsp);
                switch_to_user(entry, rsp, pml4, init_proc->kernel_rsp);
            }
            vga_putln("[INIT] process created but current process lookup failed", ATTR_DEFAULT);
        } else {
            vga_puts("[INIT] process creation failed rc=", ATTR_DEFAULT);
            vga_put_hex((u64)(u32)pid, ATTR_DEFAULT);
            vga_putln("", ATTR_DEFAULT);
        }
    } else {
        vga_puts("[INIT] /sbin/init ELF load failed rc=", ATTR_DEFAULT);
        vga_put_hex((u64)(u32)init_load_rc, ATTR_DEFAULT);
        vga_putln("", ATTR_DEFAULT);
    }

    for (;;) {
        __asm__ volatile("hlt");
    }
}
