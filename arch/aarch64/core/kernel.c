
#include "drivers/video/vga.h"
#include "drivers/input/keyboard.h"
#include "drivers/system/timer.h"
#include "drivers/system/block.h"
#include "fs/vfs.h"
#include "fs/ext2.h"
#include "shell/shell.h"
#include "include/io.h"
#include "include/types.h"
#include "include/version.h"
#include "include/mm.h"
#include "drivers/system/interrupts.h"
#include "drivers/system/tty.h"

extern volatile u64 tick_count;
void arch_init_interrupts(void);

void kernel_main(void) {
    vga_init();
    vga_clear();
    kbd_init();

    vga_putln("=========================================", ATTR_HEADER);
    vga_putln("Pinex " OS_VER " \"AARCH64\"",    ATTR_HEADER);
    vga_putln("=========================================", ATTR_HEADER);
    vga_putln("", ATTR_DEFAULT);
    vga_putln("Initializing memory management...", ATTR_INFO);
    mm_init(NULL);
    vga_putln("Initializing VFS...", ATTR_INFO);
    vfs_init();
    vga_putln("Setting up interrupts...", ATTR_INFO);
    arch_init_interrupts();
    vga_putln("Initializing timer...", ATTR_INFO);
    timer_init(1000);
    vga_putln("=========================================", ATTR_HEADER);

    shell_init();
    tty_init();
    shell_run();

    for (;;) {
        __asm__ volatile("wfi");
    }
}