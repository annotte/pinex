
#include "../drivers/video/vga.h"
#include "../include/io.h"
#include "../include/types.h"

void kpanic(const char* msg) {
    vga_cursor_enable(false);
    vga_clear();

    u8 panic_attr = ATTR_ERROR;
    vga_putln("!! KERNEL PANIC !!", panic_attr);
    vga_puts("acore ", panic_attr);
    vga_putln(msg, panic_attr);
    vga_putln("System halted. Please reboot.", panic_attr);

    halt_forever();
}

void kpanic_val(const char* msg, u64 val) {
    vga_cursor_enable(false);

    vga_clear();

    u8 panic_attr = ATTR_ERROR;
    vga_putln("!! KERNEL PANIC !!", panic_attr);
    vga_puts(msg, panic_attr);
    vga_puts(" = ", panic_attr);
    vga_put_hex(val, panic_attr);
    vga_putc('\n', panic_attr);
    vga_putln("System halted. Please reboot.", panic_attr);

    halt_forever();
}
