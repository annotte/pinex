#include "smp.h"
#include "boot.h"
#include "gdt.h"
#include "interrupts.h"
#include "paging.h"
#include <vga.h>
#include <mm.h>

cpu_local_t g_cpu_locals[MAX_CPUS];
int g_cpu_count = 1;

int smp_get_cpu_id(void) {
    u32 id = lapic_get_id();
    for (int i = 0; i < g_cpu_count; i++) {
        if (g_cpu_locals[i].lapic_id == id)
            return i;
    }
    return 0;
}

void ap_main(cpu_local_t *cpu) {
    cpu->booted = 1;

    vga_lock_acquire_public();
    vga_puts_raw("  [SMP] AP online: cpu=", ATTR_DEFAULT);
    vga_put_u64_raw((u64)cpu->cpu_id, ATTR_DEFAULT);
    vga_puts_raw(" lapic=", ATTR_DEFAULT);
    vga_put_u64_raw((u64)cpu->lapic_id, ATTR_DEFAULT);
    vga_putc_raw('\n', ATTR_DEFAULT);
    vga_lock_release_public();

    gdt_init();
    idt_init();

    cpu->alive = 1;
    __asm__ volatile("sti");
    for (;;) {
        __asm__ volatile("hlt");
    }
}

__attribute__((naked)) void ap_entry(void *arg __attribute__((unused))) {
    __asm__ volatile(
        "mov (%rdi), %rsp\n"
        "xor %rbp, %rbp\n"
        "push $0\n"
        "jmp ap_main\n"
    );
}

void smp_init(void) {
    boot_smp_init();

    int total = boot_smp_count();
    if (total < 1) {
        vga_putln("  [SMP] no SMP info, running single-core", ATTR_WARN);
        g_cpu_count = 1;
        return;
    }

    int bsp_idx = -1;
    for (int i = 0; i < total; i++) {
        if (boot_smp_is_bsp(i)) { bsp_idx = i; break; }
    }
    if (bsp_idx < 0) bsp_idx = 0;

    g_cpu_count = 1;
    g_cpu_locals[0].cpu_id = 0;
    g_cpu_locals[0].lapic_id = boot_smp_lapic_id(bsp_idx);
    g_cpu_locals[0].booted = 1;
    g_cpu_locals[0].alive = 1;

    for (int i = 0; i < total && g_cpu_count < MAX_CPUS; i++) {
        if (i == bsp_idx) continue;

        cpu_local_t *loc = &g_cpu_locals[g_cpu_count];
        loc->cpu_id = g_cpu_count;
        loc->lapic_id = boot_smp_lapic_id(i);
        loc->booted = 0;
        loc->alive = 0;

        u64 pages = 4;
        u64 phys = phys_alloc_pages(pages);
        if (!phys) {
            vga_putln("  [SMP] failed to alloc AP stack, skipping CPU", ATTR_WARN);
            continue;
        }
        loc->stack_top = (u64)PHYS_TO_VIRT(phys) + pages * 0x1000;

        if (boot_start_ap(i, loc) != 0) {
            vga_putln("  [SMP] failed to start AP, skipping CPU", ATTR_WARN);
            continue;
        }
        g_cpu_count++;
    }

    vga_lock_acquire_public();
    vga_puts_raw("  [SMP] ", ATTR_DEFAULT);
    vga_put_u64_raw((u64)g_cpu_count, ATTR_DEFAULT);
    vga_putln_raw(" CPUs (incl. BSP) requested", ATTR_DEFAULT);
    vga_lock_release_public();

    for (int i = 1; i < g_cpu_count; i++) {
        int timeout = 2000000000;
        while (!g_cpu_locals[i].alive && timeout-- > 0)
            __asm__ volatile("pause");
        if (timeout <= 0) {
            vga_lock_acquire_public();
            vga_puts_raw("  [SMP] WARN: AP cpu=", ATTR_WARN);
            vga_put_u64_raw((u64)i, ATTR_WARN);
            vga_putln_raw(" did not boot", ATTR_WARN);
            vga_lock_release_public();
        }
    }

    int online = 1;
    for (int i = 1; i < g_cpu_count; i++)
        if (g_cpu_locals[i].alive) online++;
    vga_lock_acquire_public();
    vga_puts_raw("  [SMP] CPUs online: ", ATTR_DEFAULT);
    vga_put_u64_raw((u64)online, ATTR_DEFAULT);
    vga_putc_raw('\n', ATTR_DEFAULT);
    vga_lock_release_public();
}
