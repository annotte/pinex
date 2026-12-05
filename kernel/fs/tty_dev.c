#include "vfs.h"
#include <vga.h>
#include <keyboard.h>
#include <string.h>
#include <io.h>

static int com1_present = -1;

static int com1_check(void) {
    if (com1_present < 0) {
        outb(0x3F8 + 7, 0x5A);
        com1_present = (inb(0x3F8 + 7) == 0x5A) ? 1 : 0;
    }
    return com1_present;
}

static char serial_readc(void) {
    if (!com1_check()) return 0;
    if (inb(0x3F8 + 5) & 1) return (char)inb(0x3F8);
    return 0;
}

static int tty_read(struct vfs_file *file, void *buf, size_t size) {
    (void)file;
    char *cbuf = (char*)buf;
    size_t read_count = 0;

    while (read_count < size) {
        char c = 0;
        while (c == 0) {
            c = kbd_read();
            if (c == 0) c = serial_readc();
            if (c == 0) vga_cursor_update();
        }

        if (c == '\r') {
            c = '\n';
            serial_readc();
        }

        cbuf[read_count++] = c;
        if (c == '\n') break;
        if (c == CTRL_C) break;
    }
    return (int)read_count;
}

static void tty_serial_echo(char c) {
    if (!com1_check()) return;
    int t = 100000;
    while (!(inb(0x3F8 + 5) & 0x20) && --t);
    if (t > 0) outb(0x3F8, c);
}

static int tty_write(struct vfs_file *file, const void *buf, size_t size) {
    (void)file;
    const char *cbuf = (const char*)buf;
    for (size_t i = 0; i < size; i++) {
        vga_putc(cbuf[i], ATTR_DEFAULT);
        tty_serial_echo(cbuf[i]);
    }
    return (int)size;
}

static int tty_close(struct vfs_file *file) {
    (void)file;
    return 0;
}

static struct vfs_file_ops tty_file_ops = {
    .read  = tty_read,
    .write = tty_write,
    .seek  = NULL,
    .close = tty_close,
};

struct vfs_file_ops* tty_get_ops(void) {
    return &tty_file_ops;
}

static int com1_read(struct vfs_file *file, void *buf, size_t size) {
    (void)file;
    if (!com1_check()) return 0;
    char *cbuf = (char*)buf;
    size_t read_count = 0;
    while (read_count < size) {
        if (inb(0x3F8 + 5) & 1) {
            cbuf[read_count++] = inb(0x3F8);
            if (read_count < size) continue;
        }
    }
    return (int)read_count;
}

static int com1_write(struct vfs_file *file, const void *buf, size_t size) {
    (void)file;
    const char *cbuf = (const char*)buf;
    for (size_t i = 0; i < size; i++) {
        int t = 100000;
        while (!(inb(0x3F8 + 5) & 0x20) && --t);
        if (t > 0) outb(0x3F8, cbuf[i]);
    }
    return (int)size;
}

static int com1_close(struct vfs_file *file) {
    (void)file;
    return 0;
}

static struct vfs_file_ops com1_file_ops = {
    .read  = com1_read,
    .write = com1_write,
    .seek  = NULL,
    .close = com1_close,
};

struct vfs_file_ops* serial_get_ops(void) {
    return &com1_file_ops;
}
