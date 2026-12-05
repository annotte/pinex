
#include "vga.h"
#include "../../include/io.h"
#include "../../include/string.h"
#include "../../font/font_data.h"
#include "../system/timer.h"

#define VGA_CTRL_REG   0x3D4
#define VGA_DATA_REG   0x3D5
#define VGA_CURSOR_HI  14
#define VGA_CURSOR_LO  15
#define VGA_CURSOR_START 10
#define VGA_CURSOR_END   11

static u8 row = 0;
static u8 col = 0;

static bool cursor_visible = true;
static bool cursor_enabled = false;
static u64 cursor_last_toggle = 0;

char vga_text[80 * 25];
u8 vga_attr[80 * 25];
static int vga_text_initialized = 0;

static void init_vga_text_buffer(void) {
    if (!vga_text_initialized) {
        kmemset(vga_text, ' ', 80 * 25);
        kmemset(vga_attr, ATTR_DEFAULT, 80 * 25);
        vga_text_initialized = 1;
    }
}

void vga_get_text_buffer(char* text, u8* attr) {
    init_vga_text_buffer();
    kmemcpy(text, vga_text, 80 * 25);
    kmemcpy(attr, vga_attr, 80 * 25);
}

static void vga_update_text_buffer(char c, u8 attr) {
    init_vga_text_buffer();
    int pos = row * 80 + col;
    if (pos >= 0 && pos < 80 * 25) {
        vga_text[pos] = c;
        vga_attr[pos] = attr;
    }
}

framebuffer_info_t fb;
int using_framebuffer = 0;
static u32 attr_to_rgb(u8 attr) {
    u8 fg = attr & 0x0F;
    static const u32 colors[16] = {
        [VGA_BLACK]         = 0x000000,
        [VGA_BLUE]          = 0x0000AA,
        [VGA_GREEN]         = 0x00AA00,
        [VGA_CYAN]          = 0x00AAAA,
        [VGA_RED]           = 0xAA0000,
        [VGA_MAGENTA]       = 0xAA00AA,
        [VGA_BROWN]         = 0xAA5500,
        [VGA_LIGHT_GREY]    = 0xAAAAAA,
        [VGA_DARK_GREY]     = 0x555555,
        [VGA_LIGHT_BLUE]    = 0x5555FF,
        [VGA_LIGHT_GREEN]   = 0x55FF55,
        [VGA_LIGHT_CYAN]    = 0x55FFFF,
        [VGA_LIGHT_RED]     = 0xFF5555,
        [VGA_LIGHT_MAGENTA] = 0xFF55FF,
        [VGA_YELLOW]        = 0xFFFF55,
        [VGA_WHITE]         = 0xFFFFFF,
    };
    return colors[fg];
}
static void fb_putc(char c, u32 x, u32 y, u32 color) {
    if (!using_framebuffer) return;
    if (x >= fb.width / 8 || y >= fb.height / 16) return;

    const u8* glyph = font8x16[(u8)c];
    u32 fb_x = x * 8;
    u32 fb_y = y * 16;

    for (u32 py = 0; py < 16 && fb_y + py < fb.height; py++) {
        u8 line = glyph[py];
        for (u32 px = 0; px < 8 && fb_x + px < fb.width; px++) {
            u32* pixel = (u32*)((u8*)fb.address +
                                (fb_y + py) * fb.pitch +
                                (fb_x + px) * (fb.bpp / 8));

            if (line & (0x80 >> px)) {
                *pixel = color;
            } else {
                *pixel = RGB_BLACK;
            }
        }
    }
}

static void fb_clear(void) {
    if (!using_framebuffer) return;
    
    for (u32 y = 0; y < fb.height; y++) {
        for (u32 x = 0; x < fb.width; x++) {
            u32* pixel = (u32*)((u8*)fb.address + y * fb.pitch + x * (fb.bpp / 8));
            *pixel = RGB_BLACK;
        }
    }
}
static void vga_cursor_update(void) {
    u64 now = timer_ticks();
    if (now - cursor_last_toggle >= 25) {
        cursor_visible = !cursor_visible;
        cursor_last_toggle = now;
    }
    
    if (!cursor_enabled) return;
    
    if (using_framebuffer) {
        u32 fb_x = col * 8;
        u32 fb_y = row * 16;
        u32 color = cursor_visible ? RGB_WHITE : RGB_BLACK;
        
        for (u32 py = 14; py < 16; py++) {
            for (u32 px = 0; px < 8; px++) {
                u32* pixel = (u32*)((u8*)fb.address +
                                    (fb_y + py) * fb.pitch +
                                    (fb_x + px) * (fb.bpp / 8));
                *pixel = color;
            }
        }
    } else {
        if (cursor_visible) {
            u16 pos = (u16)(row * VGA_WIDTH + col);
            outb(VGA_CTRL_REG, VGA_CURSOR_HI);
            outb(VGA_DATA_REG, (u8)(pos >> 8));
            outb(VGA_CTRL_REG, VGA_CURSOR_LO);
            outb(VGA_DATA_REG, (u8)(pos & 0xFF));
        } else {
            outb(VGA_CTRL_REG, VGA_CURSOR_START);
            outb(VGA_DATA_REG, 0x20);
        }
    }
}
static void vga_cursor_sync(void) {
    if (using_framebuffer) return;
    
    u16 pos = (u16)(row * VGA_WIDTH + col);
    outb(VGA_CTRL_REG, VGA_CURSOR_HI);
    outb(VGA_DATA_REG, (u8)(pos >> 8));
    outb(VGA_CTRL_REG, VGA_CURSOR_LO);
    outb(VGA_DATA_REG, (u8)(pos & 0xFF));
}

static void vga_scroll_up(void) {
    if (using_framebuffer) {
        u32 line_height = 16;
        u32 line_bytes = fb.pitch * line_height;
        u32 fb_lines = fb.height / line_height;
        u8* src = (u8*)fb.address + line_bytes;
        u8* dst = (u8*)fb.address;
        u32 copy_bytes = line_bytes * (fb_lines - 1);
        u64* src64 = (u64*)src;
        u64* dst64 = (u64*)dst;
        u32 blocks = copy_bytes / 8;
        u32 remainder = copy_bytes % 8;

        for (u32 i = 0; i < blocks; i++) {
            dst64[i] = src64[i];
        }
        u8* src8 = (u8*)(src64 + blocks);
        u8* dst8 = (u8*)(dst64 + blocks);
        for (u32 i = 0; i < remainder; i++) {
            dst8[i] = src8[i];
        }
        u32 last_line_y = (fb_lines - 1) * line_height;
        u8* line_start = (u8*)fb.address + last_line_y * fb.pitch;
        u32 bytes_to_clear = fb.pitch * line_height;
        u64* line64 = (u64*)line_start;
        u32 blocks64 = bytes_to_clear / sizeof(u64);
        u64 zero64 = 0;
        for (u32 i = 0; i < blocks64; i++) {
            line64[i] = zero64;
        }
        u8* line8 = (u8*)(line64 + blocks64);
        u32 remainder8 = bytes_to_clear % sizeof(u64);
        for (u32 i = 0; i < remainder8; i++) {
            line8[i] = 0;
        }
        row = (u8)(fb_lines - 1);
    } else {
        for (int i = 0; i < (VGA_HEIGHT - 1) * VGA_WIDTH; i++) {
            VGA_BASE[i] = VGA_BASE[i + VGA_WIDTH];
        }
        u16 blank = (u16)((u16)ATTR_DEFAULT << 8) | ' ';
        for (int i = (VGA_HEIGHT - 1) * VGA_WIDTH; i < VGA_HEIGHT * VGA_WIDTH; i++) {
            VGA_BASE[i] = blank;
        }
        row = VGA_HEIGHT - 1;
    }
    
    init_vga_text_buffer();
    for (int i = 0; i < (80 * 25 - 80); i++) {
        vga_text[i] = vga_text[i + 80];
        vga_attr[i] = vga_attr[i + 80];
    }
    for (int i = 80 * 25 - 80; i < 80 * 25; i++) {
        vga_text[i] = ' ';
        vga_attr[i] = ATTR_DEFAULT;
    }
}

void vga_set_framebuffer(framebuffer_info_t* info) {
    if (info && info->address) {
        fb = *info;
        using_framebuffer = 1;
        fb_clear();
    }
}

void vga_init(void) {
    if (using_framebuffer) {
        vga_clear();
    } else {
        vga_cursor_enable(true);
        vga_clear();
    }
}

void vga_clear(void) {
    if (using_framebuffer) {
        fb_clear();
    } else {
        u16 blank = (u16)((u16)ATTR_DEFAULT << 8) | ' ';
        for (int i = 0; i < VGA_WIDTH * VGA_HEIGHT; i++)
            VGA_BASE[i] = blank;
    }
    row = 0;
    col = 0;
    
    if (!using_framebuffer) {
        vga_cursor_sync();
    }
}

void vga_putc(char c, u8 attr) {
    u32 max_col = using_framebuffer ? fb.width / 8 : VGA_WIDTH;
    u32 max_row = using_framebuffer ? fb.height / 16 : VGA_HEIGHT;
    
    switch (c) {
        case '\n':
            col = 0;
            row++;
            break;
        case '\r':
            col = 0;
            break;
        case '\b':
            if (col > 0) {
                col--;
                if (using_framebuffer) {
                    fb_putc(' ', col, row, RGB_BLACK);
                } else {
                    VGA_BASE[row * VGA_WIDTH + col] = ((u16)attr << 8) | ' ';
                }
            }
            break;
        case '\t':
            col = (u8)((col + 8) & ~7);
            if (col >= max_col) {
                col = 0;
                row++;
            }
            break;
        default:
            if (using_framebuffer) {
                fb_putc((char)c, col, row, attr_to_rgb(attr));
            } else {
                VGA_BASE[row * VGA_WIDTH + col] = ((u16)attr << 8) | (u8)c;
            }
            vga_update_text_buffer(c, attr);
            col++;
            if (col >= max_col) {
                col = 0;
                row++;
            }
            break;
    }

    if (row >= max_row) {
        vga_scroll_up();
    }

    vga_cursor_update();
}

void vga_puts(const char* s, u8 attr) {
    while (*s) vga_putc(*s++, attr);
}

void vga_putln(const char* s, u8 attr) {
    vga_puts(s, attr);
    vga_putc('\n', attr);
}

void vga_put_u64(u64 n, u8 attr) {
    char buf[21];
    ku64_to_dec(n, buf);
    vga_puts(buf, attr);
}

void vga_put_hex(u64 n, u8 attr) {
    char buf[17];
    vga_puts("0x", attr);
    ku64_to_hex(n, buf);
    vga_puts(buf, attr);
}

void vga_set_cursor(u8 r, u8 c_) {
    row = r;
    col = c_;
    if (!using_framebuffer) vga_cursor_sync();
}

u8 vga_get_row(void) { return row; }
u8 vga_get_col(void) { return col; }

u32 vga_cols(void) {
    return using_framebuffer ? (u32)(fb.width / 8) : VGA_WIDTH;
}

u32 vga_rows(void) {
    return using_framebuffer ? (u32)(fb.height / 16) : VGA_HEIGHT;
}

void vga_cursor_enable(bool enable) {
    cursor_enabled = enable;
    cursor_visible = true;
    cursor_last_toggle = 0;
    
    if (using_framebuffer) return;
    
    outb(VGA_CTRL_REG, VGA_CURSOR_START);
    if (!enable) {
        outb(VGA_DATA_REG, 0x20);
    } else {
        outb(VGA_DATA_REG, 13);
        outb(VGA_CTRL_REG, VGA_CURSOR_END);
        outb(VGA_DATA_REG, 14);
    }
}

void vga_clear_row(u8 r, u8 attr) {
    if (using_framebuffer) {
        u32 max_col = fb.width / 8;
        for (u32 i = 0; i < max_col; i++) {
            fb_putc(' ', i, r, RGB_BLACK);
        }
    } else {
        u16 blank = (u16)((u16)attr << 8) | ' ';
        for (int i = r * VGA_WIDTH; i < (r + 1) * VGA_WIDTH; i++)
            VGA_BASE[i] = blank;
    }
}
