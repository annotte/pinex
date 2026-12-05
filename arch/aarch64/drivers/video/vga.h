
#ifndef VGA_H
#define VGA_H
#include "types.h"

#define VGA_BASE        ((volatile u16*)0xB8000)
#define VGA_WIDTH       80
#define VGA_HEIGHT      25

typedef struct {
    u64 address;       
    u32 pitch;          
    u32 width;          
    u32 height;         
    u8 bpp;             
    u8 type;            
} framebuffer_info_t;

typedef enum {
    VGA_BLACK         = 0,
    VGA_BLUE          = 1,
    VGA_GREEN         = 2,
    VGA_CYAN          = 3,
    VGA_RED           = 4,
    VGA_MAGENTA       = 5,
    VGA_BROWN         = 6,
    VGA_LIGHT_GREY    = 7,
    VGA_DARK_GREY     = 8,
    VGA_LIGHT_BLUE    = 9,
    VGA_LIGHT_GREEN   = 10,
    VGA_LIGHT_CYAN    = 11,
    VGA_LIGHT_RED     = 12,
    VGA_LIGHT_MAGENTA = 13,
    VGA_YELLOW        = 14,
    VGA_WHITE         = 15,
} vga_color_t;

#define RGB_BLACK       0x000000
#define RGB_WHITE       0xFFFFFF
#define RGB_GREEN       0x00FF00
#define RGB_RED         0xFF0000
#define RGB_BLUE        0x0000FF
#define RGB_CYAN        0x00FFFF
#define RGB_YELLOW      0xFFFF00
#define RGB_GREY        0x808080

#define VGA_ATTR(fg, bg)  ((u8)(((bg) << 4) | (fg)))

#define ATTR_DEFAULT  VGA_ATTR(VGA_LIGHT_GREY,  VGA_BLACK)
#define ATTR_INPUT    VGA_ATTR(VGA_WHITE,       VGA_BLACK)
#define ATTR_OK       VGA_ATTR(VGA_LIGHT_GREEN, VGA_BLACK)
#define ATTR_WARN     VGA_ATTR(VGA_YELLOW,      VGA_BLACK)
#define ATTR_ERROR    VGA_ATTR(VGA_LIGHT_RED,   VGA_BLACK)
#define ATTR_INFO     VGA_ATTR(VGA_LIGHT_CYAN,  VGA_BLACK)
#define ATTR_PROMPT   VGA_ATTR(VGA_LIGHT_GREEN, VGA_BLACK)
#define ATTR_PATH     VGA_ATTR(VGA_LIGHT_CYAN,  VGA_BLACK)
#define ATTR_HEADER   VGA_ATTR(VGA_LIGHT_CYAN,  VGA_BLACK)
#define ATTR_DIM      VGA_ATTR(VGA_DARK_GREY,   VGA_BLACK)
#define ATTR_STATUS   VGA_ATTR(VGA_BLACK,       VGA_LIGHT_GREY)
#define ATTR_STATUS_BOLD VGA_ATTR(VGA_WHITE,     VGA_LIGHT_GREY)
#define ATTR_HELP     VGA_ATTR(VGA_DARK_GREY,   VGA_BLUE)

void vga_init(void);
void vga_set_framebuffer(framebuffer_info_t* info);
void vga_clear(void);
void vga_putc(char c, u8 attr);
void vga_puts(const char* s, u8 attr);
void vga_putln(const char* s, u8 attr);
void vga_put_u64(u64 n, u8 attr);
void vga_put_hex(u64 n, u8 attr);
void vga_set_cursor(u8 row, u8 col);
u8 vga_get_row(void);
u8 vga_get_col(void);
u32 vga_cols(void);
u32 vga_rows(void);
void vga_cursor_enable(bool enable);
void vga_clear_row(u8 row, u8 attr);
void vga_get_text_buffer(char* text, u8* attr);

extern framebuffer_info_t fb;
extern int using_framebuffer;

#endif
