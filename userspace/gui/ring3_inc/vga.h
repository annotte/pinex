#ifndef RING3_VGA_H
#define RING3_VGA_H
#include "../../include/types.h"

/* framebuffer_info_t для ring-3 GUI: заполняется из SYS_FB_INFO + SYS_FB_MAP */
typedef struct {
    u32 width;
    u32 height;
    u32 pitch;
    void *address;
    u8  bpp;
    u8  _pad[3];
} framebuffer_info_t;

extern framebuffer_info_t fb;
extern int using_framebuffer;

framebuffer_info_t fb = {0};
int using_framebuffer = 0;

#define VGA_WIDTH  80
#define VGA_HEIGHT 25
#define VGA_BASE   ((volatile u16 *)0xB8000)
#define VGA_ATTR(fg, bg) 0
#define VGA_LIGHT_GREY 0
#define VGA_BLACK 0
#define ATTR_INFO    0
#define ATTR_DEFAULT 0
#define ATTR_WARN    0

/* в ring-3 нет VGA-текстового режима — всё рисуется в fb, заглушки безопасны */
static inline void vga_clear(void) {}
static inline void vga_putln(const char *s, int a) { (void)s; (void)a; }
static inline void vga_puts(const char *s, int a)  { (void)s; (void)a; }
static inline void vga_put_hex(int v, int a)       { (void)v; (void)a; }
static inline void vga_put_char(char c, int x, int y, int a) { (void)c;(void)x;(void)y;(void)a; }

#endif
