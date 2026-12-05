#include "vga.h"
#include "../../include/io.h"
#include "../../include/string.h"
#include "../../font/font_data.h"
#include <timer.h>

#define VGA_CTRL_REG   0x3D4
#define VGA_DATA_REG   0x3D5
#define VGA_CURSOR_HI  14
#define VGA_CURSOR_LO  15
#define VGA_CURSOR_START 10
#define VGA_CURSOR_END   11

static volatile int vga_output_lock = 0;

static void vga_putc_unlocked(char c, u8 attr);
static void vga_puts_unlocked(const char* s, u8 attr);

static void vga_lock_acquire(void) {
    __asm__ volatile(
        "1: lock btsl $0, %0\n"
        "   jnc 2f\n"
        "   pause\n"
        "   jmp 1b\n"
        "2:"
        : "+m"(vga_output_lock) : : "memory", "cc");
}

static void vga_lock_release(void) {
    __asm__ volatile("lock btrl $0, %0"
        : "+m"(vga_output_lock) : : "memory", "cc");
}

int vga_lock_try_acquire(void) {
    int got;
    __asm__ volatile("lock btsl $0, %1\n"
        "sbb %0, %0"
        : "=r"(got) : "m"(vga_output_lock) : "cc", "memory");
    return got == 0;
}

bool vga_lock_is_held(void) {
    return vga_output_lock != 0;
}

void vga_lock_release_public(void) {
    vga_lock_release();
}

void vga_lock_acquire_public(void) {
    vga_lock_acquire();
}

void vga_puts_raw(const char* s, u8 attr) {
    vga_puts_unlocked(s, attr);
}

void vga_putc_raw(char c, u8 attr) {
    vga_putc_unlocked(c, attr);
}

void vga_put_u64_raw(u64 n, u8 attr) {
    char buf[21];
    ku64_to_dec(n, buf);
    vga_puts_unlocked(buf, attr);
}

void vga_putln_raw(const char* s, u8 attr) {
    vga_puts_unlocked(s, attr);
    vga_putc_unlocked('\n', attr);
}

static u8 row = 0;
static u8 col = 0;

void vga_report_exception(u64 vector, u64 rip, u64 error_code) {
    char buf[17];
    if (!vga_lock_try_acquire()) return;
    vga_puts_unlocked("\r\n[EXCEPTION] ", ATTR_DEFAULT);
    vga_puts_unlocked("0x", ATTR_DEFAULT);
    ku64_to_hex(vector, buf);
    vga_puts_unlocked(buf, ATTR_DEFAULT);
    vga_puts_unlocked(" RIP=", ATTR_DEFAULT);
    vga_puts_unlocked("0x", ATTR_DEFAULT);
    ku64_to_hex(rip, buf);
    vga_puts_unlocked(buf, ATTR_DEFAULT);
    vga_puts_unlocked(" ERR=", ATTR_DEFAULT);
    vga_puts_unlocked("0x", ATTR_DEFAULT);
    ku64_to_hex(error_code, buf);
    vga_puts_unlocked(buf, ATTR_DEFAULT);
    vga_putc_unlocked('\n', ATTR_DEFAULT);
    vga_lock_release();
}


static bool cursor_visible = true;
static bool cursor_enabled = false;
static u64 cursor_last_toggle = 0;

char vga_text[80 * 25];
u8 vga_attr[80 * 25];
static int vga_text_initialized = 0;

// ANSI цветовое состояние
static int ansi_st = 0;
static int ansi_p[8];
static int ansi_np;
static int ansi_cur;
static u8 ansi_fg = VGA_LIGHT_GREY;
static u8 ansi_bg = VGA_BLACK;
static int ansi_bold = 0;
static int ansi_reverse = 0;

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

#define CURSOR_BLINK_TICKS 250

void vga_cursor_draw_at(u8 r, u8 c) {
    if (!cursor_enabled || !using_framebuffer) return;
    u32 max_row = fb.height / 16;
    u32 max_col = fb.width / 8;
    if (r >= max_row || c >= max_col) return;
    u32 bpp = fb.bpp / 8;
    for (u32 py = 14; py < 16; py++) {
        u32* line = (u32*)((u8*)fb.address + (r * 16 + py) * fb.pitch + c * 8 * bpp);
        for (u32 px = 0; px < 8; px++)
            line[px] = cursor_visible ? RGB_WHITE : RGB_BLACK;
    }
}

void vga_cursor_erase_at(u8 r, u8 c) {
    if (!cursor_enabled || !using_framebuffer) return;
    u32 max_row = fb.height / 16;
    u32 max_col = fb.width / 8;
    if (r >= max_row || c >= max_col) return;
    u32 bpp = fb.bpp / 8;
    for (u32 py = 14; py < 16; py++) {
        u32* line = (u32*)((u8*)fb.address + (r * 16 + py) * fb.pitch + c * 8 * bpp);
        for (u32 px = 0; px < 8; px++)
            line[px] = RGB_BLACK;
    }
}

void vga_cursor_update(void) {
    if (!cursor_enabled) return;

    u64 now = timer_ticks();
    if (now - cursor_last_toggle >= CURSOR_BLINK_TICKS) {
        cursor_visible = !cursor_visible;
        cursor_last_toggle = now;
    }

    if (using_framebuffer) {
        vga_cursor_draw_at(row, col);
    } else {
        u16 pos = (u16)(row * VGA_WIDTH + col);
        outb(VGA_CTRL_REG, VGA_CURSOR_HI);
        outb(VGA_DATA_REG, (u8)(pos >> 8));
        outb(VGA_CTRL_REG, VGA_CURSOR_LO);
        outb(VGA_DATA_REG, (u8)(pos & 0xFF));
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
        u32 qwords = copy_bytes / 8;
        u32 rem8 = copy_bytes % 8;

        __asm__ volatile("rep movsq"
            : "+D"(dst), "+S"(src), "+c"(qwords)
            : : "memory");

        if (rem8) {
            u8* s8 = src;
            u8* d8 = dst;
            for (u32 i = 0; i < rem8; i++) d8[i] = s8[i];
        }

        u32 last_line_y = (fb_lines - 1) * line_height;
        u8* clear_start = (u8*)fb.address + last_line_y * fb.pitch;
        u32 clear_bytes = fb.pitch * line_height;
        u32 clear_qwords = clear_bytes / 8;
        u32 clear_rem = clear_bytes % 8;

        __asm__ volatile("rep stosq"
            : "+D"(clear_start), "+c"(clear_qwords)
            : "a"(0ULL) : "memory");

        if (clear_rem) {
            u8* c8 = clear_start;
            for (u32 i = 0; i < clear_rem; i++) c8[i] = 0;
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
    vga_cursor_enable(true);
    vga_clear();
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
    
    // Сбрасываем ANSI состояние
    ansi_st = 0;
    ansi_np = 0;
    ansi_cur = 0;
    ansi_fg = VGA_LIGHT_GREY;
    ansi_bg = VGA_BLACK;
    ansi_bold = 0;
    ansi_reverse = 0;
    
    if (!using_framebuffer) {
        vga_cursor_sync();
    }
}

static void ansi_clear_eos(u8 attr) {
    u32 max_col = using_framebuffer ? fb.width / 8 : VGA_WIDTH;
    u32 max_row = using_framebuffer ? fb.height / 16 : VGA_HEIGHT;
    u8 r0 = row, c0 = col;
    for (u32 r = r0; r < max_row; r++) {
        u32 c_start = (r == r0) ? c0 : 0;
        for (u32 c = c_start; c < max_col; c++) {
            if (using_framebuffer) fb_putc(' ', c, r, RGB_BLACK);
            else VGA_BASE[r * VGA_WIDTH + c] = ((u16)attr << 8) | ' ';
            if (r < 25 && c < 80) {
                init_vga_text_buffer();
                vga_text[r * 80 + c] = ' ';
                vga_attr[r * 80 + c] = attr;
            }
        }
    }
    row = r0;
    col = c0;
}

static int ansi_feed(char c, u8 attr) {
    u32 max_col = using_framebuffer ? fb.width / 8 : VGA_WIDTH;
    u32 max_row = using_framebuffer ? fb.height / 16 : VGA_HEIGHT;

    if (c == '\033') {
        ansi_st = 1;
        ansi_np = 0;
        ansi_cur = 0;
        return 1;
    }
    if (ansi_st == 1) {
        if (c == '[') {
            ansi_st = 2;
            ansi_np = 0;
            ansi_cur = 0;
            return 1;
        }
        ansi_st = 0;
        return 0;
    }
    if (ansi_st != 2) return 0;

    if (c >= '0' && c <= '9') {
        ansi_cur = ansi_cur * 10 + (c - '0');
        if (ansi_cur > 9999) ansi_cur = 9999;
        return 1;
    }
    if (c == ';') {
        if (ansi_np < 8) ansi_p[ansi_np++] = ansi_cur;
        ansi_cur = 0;
        return 1;
    }

    if (ansi_np < 8) ansi_p[ansi_np++] = ansi_cur;
    ansi_st = 0;

    int p0 = ansi_np > 0 ? ansi_p[0] : 0;
    int p1 = ansi_np > 1 ? ansi_p[1] : 0;

    switch (c) {
        case 'H':
        case 'f': {
            int r = (p0 > 0 ? p0 : 1) - 1;
            int cc = (p1 > 0 ? p1 : 1) - 1;
            if (r < 0) r = 0;
            if (cc < 0) cc = 0;
            if ((u32)r >= max_row) r = (int)max_row - 1;
            if ((u32)cc >= max_col) cc = (int)max_col - 1;
            vga_cursor_erase_at(row, col);
            row = (u8)r;
            col = (u8)cc;
            break;
        }
        case 'J':
            if (p0 == 2 || p0 == 0) {
                vga_clear();
            } else if (p0 == 0) {
                ansi_clear_eos(attr);
            }
            break;
        case 'K': {
            /* ANSI EL: 0 = cursor to end, 1 = start through cursor,
               2 = entire line.  History redraw relies on EL 2. */
            u32 c_start = col;
            u32 c_end = max_col;
            if (p0 == 1) { c_start = 0; c_end = (u32)col + 1; }
            else if (p0 == 2) { c_start = 0; c_end = max_col; }
            for (u32 c = c_start; c < c_end; c++) {
                if (using_framebuffer) fb_putc(' ', c, row, RGB_BLACK);
                else VGA_BASE[row * VGA_WIDTH + c] = ((u16)attr << 8) | ' ';
            }
            break;
        }
        case 'A': {
            int n = p0 > 0 ? p0 : 1;
            vga_cursor_erase_at(row, col);
            if (row > n) row = (u8)(row - n); else row = 0;
            break;
        }
        case 'B': {
            int n = p0 > 0 ? p0 : 1;
            vga_cursor_erase_at(row, col);
            if (row + n < max_row) row = (u8)(row + n); else row = (u8)(max_row - 1);
            break;
        }
        case 'C': {
            int n = p0 > 0 ? p0 : 1;
            if (col + n < max_col) col = (u8)(col + n); else col = (u8)(max_col - 1);
            break;
        }
        case 'D': {
            int n = p0 > 0 ? p0 : 1;
            if (col > n) col = (u8)(col - n); else col = 0;
            break;
        }
        case 'G': {
            int cc = p0 > 0 ? p0 : 1;
            if (cc > (int)max_col) cc = (int)max_col;
            if (cc < 0) cc = 0;
            vga_cursor_erase_at(row, col);
            col = (u8)(cc - 1);
            break;
        }
        case 'm': {
            // Обработка цветов ANSI
            for (int i = 0; i < ansi_np; i++) {
                int code = ansi_p[i];
                
                if (code >= 30 && code <= 37) {
                    // Цвет текста
                    static const u8 fg_colors[] = {
                        VGA_BLACK,        // 30
                        VGA_RED,          // 31
                        VGA_GREEN,        // 32
                        VGA_YELLOW,       // 33
                        VGA_BLUE,         // 34
                        VGA_MAGENTA,      // 35
                        VGA_CYAN,         // 36
                        VGA_LIGHT_GREY    // 37
                    };
                    ansi_fg = fg_colors[code - 30];
                    if (ansi_bold) {
                        static const u8 bold_fg_colors[] = {
                            VGA_DARK_GREY,        // 30
                            VGA_LIGHT_RED,        // 31
                            VGA_LIGHT_GREEN,      // 32
                            VGA_YELLOW,           // 33
                            VGA_LIGHT_BLUE,       // 34
                            VGA_LIGHT_MAGENTA,    // 35
                            VGA_LIGHT_CYAN,       // 36
                            VGA_WHITE             // 37
                        };
                        ansi_fg = bold_fg_colors[code - 30];
                    }
                } else if (code >= 40 && code <= 47) {
                    // Цвет фона
                    static const u8 bg_colors[] = {
                        VGA_BLACK,        // 40
                        VGA_RED,          // 41
                        VGA_GREEN,        // 42
                        VGA_YELLOW,       // 43
                        VGA_BLUE,         // 44
                        VGA_MAGENTA,      // 45
                        VGA_CYAN,         // 46
                        VGA_LIGHT_GREY    // 47
                    };
                    ansi_bg = bg_colors[code - 40];
                } else if (code >= 90 && code <= 97) {
                    // Яркие цвета текста (AIXTERM)
                    static const u8 bright_fg_colors[] = {
                        VGA_DARK_GREY,        // 90
                        VGA_LIGHT_RED,        // 91
                        VGA_LIGHT_GREEN,      // 92
                        VGA_YELLOW,           // 93
                        VGA_LIGHT_BLUE,       // 94
                        VGA_LIGHT_MAGENTA,    // 95
                        VGA_LIGHT_CYAN,       // 96
                        VGA_WHITE             // 97
                    };
                    ansi_fg = bright_fg_colors[code - 90];
                } else if (code >= 100 && code <= 107) {
                    // Яркие цвета фона (AIXTERM)
                    static const u8 bright_bg_colors[] = {
                        VGA_DARK_GREY,        // 100
                        VGA_LIGHT_RED,        // 101
                        VGA_LIGHT_GREEN,      // 102
                        VGA_YELLOW,           // 103
                        VGA_LIGHT_BLUE,       // 104
                        VGA_LIGHT_MAGENTA,    // 105
                        VGA_LIGHT_CYAN,       // 106
                        VGA_WHITE             // 107
                    };
                    ansi_bg = bright_bg_colors[code - 100];
                } else if (code == 0) {
                    // Сброс
                    ansi_fg = VGA_LIGHT_GREY;
                    ansi_bg = VGA_BLACK;
                    ansi_bold = 0;
                    ansi_reverse = 0;
                } else if (code == 1) {
                    // Bold
                    ansi_bold = 1;
                } else if (code == 22) {
                    // Отключить bold
                    ansi_bold = 0;
                } else if (code == 7) {
                    // Reverse video
                    ansi_reverse = 1;
                } else if (code == 27) {
                    // Отключить reverse
                    ansi_reverse = 0;
                }
            }
            break;
        }
        default:
            break;
    }
    vga_cursor_update();
    return 1;
}

static void vga_putc_unlocked(char c, u8 attr) {
    u32 max_col = using_framebuffer ? fb.width / 8 : VGA_WIDTH;
    u32 max_row = using_framebuffer ? fb.height / 16 : VGA_HEIGHT;

    // Определяем финальный атрибут
    u8 final_attr;
    if (ansi_st == 0 || ansi_st == 2) {
        // Используем ANSI цвета если они были установлены
        u8 fg = ansi_fg;
        u8 bg = ansi_bg;
        if (ansi_reverse) {
            u8 tmp = fg;
            fg = bg;
            bg = tmp;
        }
        final_attr = VGA_ATTR(fg, bg);
    } else {
        final_attr = attr;
    }

    if (ansi_feed(c, final_attr)) return;

    switch (c) {
        case '\n':
            vga_cursor_erase_at(row, col);
            col = 0;
            row++;
            break;
        case '\r':
            vga_cursor_erase_at(row, col);
            col = 0;
            break;
        case '\b':
            vga_cursor_erase_at(row, col);
            if (col > 0) {
                col--;
                if (using_framebuffer) {
                    fb_putc(' ', col, row, RGB_BLACK);
                } else {
                    VGA_BASE[row * VGA_WIDTH + col] = ((u16)final_attr << 8) | ' ';
                }
            }
            break;
        case '\t':
            vga_cursor_erase_at(row, col);
            col = (u8)((col + 8) & ~7);
            if (col >= max_col) {
                col = 0;
                row++;
            }
            break;
        default:
            if (using_framebuffer) {
                fb_putc((char)c, col, row, attr_to_rgb(final_attr));
            } else {
                VGA_BASE[row * VGA_WIDTH + col] = ((u16)final_attr << 8) | (u8)c;
            }
            vga_update_text_buffer(c, final_attr);
            col++;
            if (col >= max_col) {
                col = 0;
                row++;
            }
            break;
    }

    if (row >= max_row) {
        vga_cursor_erase_at(row, col);
        vga_scroll_up();
    }

    vga_cursor_update();
}

void vga_putc(char c, u8 attr) {
    vga_lock_acquire();
    vga_putc_unlocked(c, attr);
    vga_lock_release();
}

static void vga_puts_unlocked(const char* s, u8 attr) {
    while (*s) vga_putc_unlocked(*s++, attr);
}

void vga_puts(const char* s, u8 attr) {
    vga_lock_acquire();
    vga_puts_unlocked(s, attr);
    vga_lock_release();
}

void vga_putln(const char* s, u8 attr) {
    vga_lock_acquire();
    vga_puts_unlocked(s, attr);
    vga_putc_unlocked('\n', attr);
    vga_lock_release();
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
    
    if (!enable) {
        outb(VGA_CTRL_REG, VGA_CURSOR_START);
        outb(VGA_DATA_REG, 0x20);
    } else {
        outb(VGA_CTRL_REG, VGA_CURSOR_START);
        outb(VGA_DATA_REG, 0x0E);
        outb(VGA_CTRL_REG, VGA_CURSOR_END);
        outb(VGA_DATA_REG, 0x0F);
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

u32 utf8_to_unicode(const char **str) {
    u8 c = (u8)**str;
    
    if ((c & 0x80) == 0) {
        (*str)++;
        return c;
    } else if ((c & 0xE0) == 0xC0) {
        u32 code = ((c & 0x1F) << 6) | ((u8)(*((*str) + 1)) & 0x3F);
        (*str) += 2;
        return code;
    } else if ((c & 0xF0) == 0xE0) {
        u32 code = ((c & 0x0F) << 12) | 
                   (((u8)(*((*str) + 1)) & 0x3F) << 6) |
                   ((u8)(*((*str) + 2)) & 0x3F);
        (*str) += 3;
        return code;
    } else if ((c & 0xF8) == 0xF0) {
        u32 code = ((c & 0x07) << 18) |
                   (((u8)(*((*str) + 1)) & 0x3F) << 12) |
                   (((u8)(*((*str) + 2)) & 0x3F) << 6) |
                   ((u8)(*((*str) + 3)) & 0x3F);
        (*str) += 4;
        return code;
    }
    
    (*str)++;
    return 0;
}

static void vga_draw_char(u32 code) {
    if (!using_framebuffer) return;
    u32 x = col * 8;
    u32 y = row * 16;
    if (x >= fb.width || y >= fb.height) return;
    const u8* glyph = font8x16[code];
    u32 color = attr_to_rgb(VGA_ATTR(ansi_fg, ansi_bg));
    for (u32 py = 0; py < 16 && y + py < fb.height; py++) {
        u8 line = glyph[py];
        for (u32 px = 0; px < 8 && x + px < fb.width; px++) {
            u32* pixel = (u32*)((u8*)fb.address + (y + py) * fb.pitch + (x + px) * (fb.bpp / 8));
            *pixel = (line & (0x80 >> px)) ? color : RGB_BLACK;
        }
    }
}

void vga_putunicode(const char *str) {
    while (*str) {
        u32 code = utf8_to_unicode(&str);
        if (code < 4096) {
            vga_draw_char(code);
        } else {
            vga_draw_char('?');
        }
    }
}