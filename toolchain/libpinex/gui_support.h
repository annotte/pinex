
#ifndef GUI_SUPPORT_H
#define GUI_SUPPORT_H

#include "types.h"

extern int using_framebuffer;
extern struct {
    u32 width;
    u32 height;
    u32 pitch;
    u32 bpp;
    void* address;
} fb;

void vga_putc(char c, u8 attr);
void vga_puts(const char* s, u8 attr);
void vga_putln(const char* s, u8 attr);
void vga_clear(void);
void vga_put_hex(u64 n, u8 attr);
void vga_put_u64(u64 n, u8 attr);
u8 vga_get_row(void);
u8 vga_get_col(void);

void fb_putc(char c, u32 x, u32 y, u32 color);
void fb_draw_string(const char* s, u32 x, u32 y, u32 color);

extern struct {
    int x;
    int y;
    u8 left;
    u8 right;
    u8 middle;
} mouse;

extern volatile int timer_fired;

typedef struct {
    u8 second;
    u8 minute;
    u8 hour;
    u8 day;
    u8 month;
    u16 year;
} rtc_time_t;

void rtc_read(rtc_time_t* out);

char kbd_read(void);
int kbd_has_data(void);

#endif
