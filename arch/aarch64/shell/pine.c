
#include "commands.h"
#include "shell.h"
#include "../drivers/video/vga.h"
#include "../include/string.h"
#include "../include/io.h"
#include "../fs/vfs.h"

#define PINE_COMPILER_PATH "/pine/Pine"

void cmd_pine(int argc, char** argv) {
    vga_putln("", ATTR_DEFAULT);
    
    if (argc < 3) {
        vga_putln("  Pine Compiler - compile Pine source to native binary", ATTR_INFO);
        vga_putln("", ATTR_DEFAULT);
        vga_putln("  Usage:", ATTR_HEADER);
        vga_putln("    pine <source.pi> <output>", ATTR_DEFAULT);
        vga_putln("", ATTR_DEFAULT);
        vga_putln("  Examples:", ATTR_HEADER);
        vga_putln("    pine hello.pi hello", ATTR_DEFAULT);
        vga_putln("    pine /pine/examples/calc.pi calc", ATTR_DEFAULT);
        vga_putln("", ATTR_DEFAULT);
        vga_putln("  After compilation, make the binary executable:", ATTR_DIM);
        vga_putln("    chmod +x <output>", ATTR_DIM);
        vga_putln("", ATTR_DEFAULT);
        vga_putln("  Documentation:", ATTR_HEADER);
        vga_putln("    cat /docs/pine-lang.txt  - Language documentation", ATTR_DEFAULT);
        vga_putln("    cat /docs/pine-quick.txt - Quick start guide", ATTR_DEFAULT);
        vga_putln("", ATTR_DEFAULT);
        return;
    }
    
    const char* source_file = argv[1];
    const char* output_file = argv[2];
    
    vga_puts("  Compiling ", ATTR_DEFAULT);
    vga_puts(source_file, ATTR_OK);
    vga_puts(" -> ", ATTR_DEFAULT);
    vga_putln(output_file, ATTR_OK);
    
    int fd = vfs_open(source_file, 0);
    if (fd < 0) {
        vga_puts("  Error: Cannot open '", ATTR_ERROR);
        vga_puts(source_file, ATTR_ERROR);
        vga_putln("'", ATTR_ERROR);
        return;
    }
    vfs_close(fd);
    vga_putln("", ATTR_DEFAULT);
    vga_putln("  [STUB] Use directly:", ATTR_WARN);
    vga_puts("    ", ATTR_DIM);
    vga_puts(PINE_COMPILER_PATH, ATTR_DIM);
    vga_puts(" ", ATTR_DIM);
    vga_puts(source_file, ATTR_DIM);
    vga_puts(" ", ATTR_DIM);
    vga_putln(output_file, ATTR_DIM);
    vga_putln("", ATTR_DEFAULT);
}
