
#include "include/mm.h"
#include "drivers/video/vga.h"
#include "include/string.h"
#include "include/types.h"

void mm_init(void* memmap) {
    (void)memmap;
    vga_putln("ARM64 memory manager initialized", ATTR_OK);
}