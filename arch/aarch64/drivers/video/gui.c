
#include "gui.h"
#include "vga.h"
#include "../input/keyboard.h"
#include "../input/mouse.h"
#include "../../include/string.h"
#include "types.h"
#include "../../font/font_data.h"

static window_t windows[MAX_WINDOWS];
static int window_count = 0;
static int active_window = -1;

static volatile u16* vga_buffer = VGA_BASE;

extern mouse_state_t mouse;

static u32 attr_to_rgb(u8 attr) {
    u8 fg = attr & 0x0F;
    static const u32 colors[16] = {
        0x000000, 0x0000AA, 0x00AA00, 0x00AAAA,
        0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
        0x555555, 0x5555FF, 0x55FF55, 0x55FFFF,
        0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
    };
    return colors[fg];
}

static void fb_put_pixel(u32 x, u32 y, u32 color) {
    if (!using_framebuffer) return;
    if (x >= fb.width || y >= fb.height) return;
    u32* pixel = (u32*)((u8*)fb.address + y * fb.pitch + x * (fb.bpp / 8));
    *pixel = color;
}

static void fb_put_rect(u32 x, u32 y, u32 w, u32 h, u32 color) {
    if (!using_framebuffer) return;
    for (u32 py = y; py < y + h && py < fb.height; py++) {
        for (u32 px = x; px < x + w && px < fb.width; px++) {
            fb_put_pixel(px, py, color);
        }
    }
}

static void fb_put_hline(u32 x, u32 y, u32 w, u32 color) {
    fb_put_rect(x, y, w, 1, color);
}

static void fb_put_vline(u32 x, u32 y, u32 h, u32 color) {
    fb_put_rect(x, y, 1, h, color);
}

static void fb_put_char(char c, u32 x, u32 y, u32 fg_color, u32 bg_color) {
    if (!using_framebuffer) return;
    if (x + 8 > fb.width || y + 16 > fb.height) return;
    
    const u8* glyph = font8x16[(u8)c];
    
    for (u32 py = 0; py < 16; py++) {
        u8 line = glyph[py];
        for (u32 px = 0; px < 8; px++) {
            if (line & (0x80 >> px)) {
                fb_put_pixel(x + px, y + py, fg_color);
            } else {
                fb_put_pixel(x + px, y + py, bg_color);
            }
        }
    }
}

static void fb_draw_string(const char* text, u32 x, u32 y, u32 fg_color) {
    if (!text) return;
    u32 pos = 0;
    while (*text) {
        const u8* glyph = font8x16[(u8)*text];
        for (u32 py = 0; py < 16; py++) {
            u8 line = glyph[py];
            for (u32 px = 0; px < 8; px++) {
                if (line & (0x80 >> px)) {
                    fb_put_pixel(x + pos * 8 + px, y + py, fg_color);
                }
            }
        }
        text++;
        pos++;
    }
}

static void fb_draw_window_frame(u32 x, u32 y, u32 w, u32 h, bool active) {
    (void)active;
    fb_put_rect(x, y, w, h, 0x000000);
}

static void fb_draw_cursor(u32 x, u32 y) {
    u32 fg = 0xFFFFFF;
    
    fb_put_pixel(x + 0, y + 0, fg);
    fb_put_pixel(x + 0, y + 1, fg);
    fb_put_pixel(x + 1, y + 1, fg);
    fb_put_pixel(x + 0, y + 2, fg);
    fb_put_pixel(x + 1, y + 2, fg);
    fb_put_pixel(x + 2, y + 2, fg);
    fb_put_pixel(x + 0, y + 3, fg);
    fb_put_pixel(x + 1, y + 3, fg);
    fb_put_pixel(x + 2, y + 3, fg);
    fb_put_pixel(x + 3, y + 3, fg);
    fb_put_pixel(x + 0, y + 4, fg);
    fb_put_pixel(x + 1, y + 4, fg);
    fb_put_pixel(x + 2, y + 4, fg);
    fb_put_pixel(x + 3, y + 4, fg);
    fb_put_pixel(x + 4, y + 4, fg);
    fb_put_pixel(x + 0, y + 5, fg);
    fb_put_pixel(x + 1, y + 5, fg);
    fb_put_pixel(x + 2, y + 5, fg);
    fb_put_pixel(x + 3, y + 5, fg);
    fb_put_pixel(x + 4, y + 5, fg);
    fb_put_pixel(x + 5, y + 5, fg);
    fb_put_pixel(x + 0, y + 6, fg);
    fb_put_pixel(x + 1, y + 6, fg);
    fb_put_pixel(x + 2, y + 6, fg);
    fb_put_pixel(x + 3, y + 6, fg);
    fb_put_pixel(x + 4, y + 6, fg);
    fb_put_pixel(x + 5, y + 6, fg);
    fb_put_pixel(x + 6, y + 6, fg);
    fb_put_pixel(x + 0, y + 7, fg);
    fb_put_pixel(x + 1, y + 7, fg);
    fb_put_pixel(x + 2, y + 7, fg);
    fb_put_pixel(x + 3, y + 7, fg);
    fb_put_pixel(x + 4, y + 7, fg);
    fb_put_pixel(x + 5, y + 7, fg);
    fb_put_pixel(x + 6, y + 7, fg);
    fb_put_pixel(x + 7, y + 7, fg);
    fb_put_pixel(x + 0, y + 8, fg);
    fb_put_pixel(x + 1, y + 8, fg);
    fb_put_pixel(x + 2, y + 8, fg);
    fb_put_pixel(x + 3, y + 8, fg);
    fb_put_pixel(x + 4, y + 8, fg);
    fb_put_pixel(x + 5, y + 8, fg);
    fb_put_pixel(x + 6, y + 8, fg);
    fb_put_pixel(x + 7, y + 8, fg);
    fb_put_pixel(x + 8, y + 8, fg);
    fb_put_pixel(x + 1, y + 9, fg);
    fb_put_pixel(x + 2, y + 9, fg);
    fb_put_pixel(x + 3, y + 9, fg);
    fb_put_pixel(x + 4, y + 9, fg);
    fb_put_pixel(x + 5, y + 9, fg);
    fb_put_pixel(x + 6, y + 9, fg);
    fb_put_pixel(x + 7, y + 9, fg);
    fb_put_pixel(x + 8, y + 9, fg);
    fb_put_pixel(x + 9, y + 9, fg);
    fb_put_pixel(x + 2, y + 10, fg);
    fb_put_pixel(x + 3, y + 10, fg);
    fb_put_pixel(x + 4, y + 10, fg);
    fb_put_pixel(x + 5, y + 10, fg);
    fb_put_pixel(x + 6, y + 10, fg);
    fb_put_pixel(x + 7, y + 10, fg);
    fb_put_pixel(x + 8, y + 10, fg);
    fb_put_pixel(x + 9, y + 10, fg);
    fb_put_pixel(x + 10, y + 10, fg);
    fb_put_pixel(x + 3, y + 11, fg);
    fb_put_pixel(x + 4, y + 11, fg);
    fb_put_pixel(x + 5, y + 11, fg);
    fb_put_pixel(x + 6, y + 11, fg);
    fb_put_pixel(x + 7, y + 11, fg);
    fb_put_pixel(x + 8, y + 11, fg);
    fb_put_pixel(x + 9, y + 11, fg);
    fb_put_pixel(x + 10, y + 11, fg);
    fb_put_pixel(x + 11, y + 11, fg);
    fb_put_pixel(x + 4, y + 12, fg);
    fb_put_pixel(x + 5, y + 12, fg);
    fb_put_pixel(x + 6, y + 12, fg);
    fb_put_pixel(x + 7, y + 12, fg);
    fb_put_pixel(x + 8, y + 12, fg);
    fb_put_pixel(x + 9, y + 12, fg);
    fb_put_pixel(x + 10, y + 12, fg);
    fb_put_pixel(x + 11, y + 12, fg);
    fb_put_pixel(x + 12, y + 12, fg);
    fb_put_pixel(x + 5, y + 13, fg);
    fb_put_pixel(x + 6, y + 13, fg);
    fb_put_pixel(x + 7, y + 13, fg);
    fb_put_pixel(x + 8, y + 13, fg);
    fb_put_pixel(x + 9, y + 13, fg);
    fb_put_pixel(x + 10, y + 13, fg);
    fb_put_pixel(x + 11, y + 13, fg);
    fb_put_pixel(x + 12, y + 13, fg);
    fb_put_pixel(x + 13, y + 13, fg);
    fb_put_pixel(x + 6, y + 14, fg);
    fb_put_pixel(x + 7, y + 14, fg);
    fb_put_pixel(x + 8, y + 14, fg);
    fb_put_pixel(x + 9, y + 14, fg);
    fb_put_pixel(x + 10, y + 14, fg);
    fb_put_pixel(x + 11, y + 14, fg);
    fb_put_pixel(x + 12, y + 14, fg);
    fb_put_pixel(x + 13, y + 14, fg);
    fb_put_pixel(x + 14, y + 14, fg);
    fb_put_pixel(x + 7, y + 15, fg);
    fb_put_pixel(x + 8, y + 15, fg);
    fb_put_pixel(x + 9, y + 15, fg);
    fb_put_pixel(x + 10, y + 15, fg);
    fb_put_pixel(x + 11, y + 15, fg);
    fb_put_pixel(x + 12, y + 15, fg);
    fb_put_pixel(x + 13, y + 15, fg);
    fb_put_pixel(x + 14, y + 15, fg);
    fb_put_pixel(x + 15, y + 15, fg);
    fb_put_pixel(x + 8, y + 16, fg);
    fb_put_pixel(x + 9, y + 16, fg);
    fb_put_pixel(x + 10, y + 16, fg);
    fb_put_pixel(x + 11, y + 16, fg);
    fb_put_pixel(x + 12, y + 16, fg);
    fb_put_pixel(x + 13, y + 16, fg);
    fb_put_pixel(x + 14, y + 16, fg);
    fb_put_pixel(x + 15, y + 16, fg);
    fb_put_pixel(x + 16, y + 16, fg);
    fb_put_pixel(x + 9, y + 17, fg);
    fb_put_pixel(x + 10, y + 17, fg);
    fb_put_pixel(x + 11, y + 17, fg);
    fb_put_pixel(x + 12, y + 17, fg);
    fb_put_pixel(x + 13, y + 17, fg);
    fb_put_pixel(x + 14, y + 17, fg);
    fb_put_pixel(x + 15, y + 17, fg);
    fb_put_pixel(x + 16, y + 17, fg);
    fb_put_pixel(x + 17, y + 17, fg);
    fb_put_pixel(x + 10, y + 18, fg);
    fb_put_pixel(x + 11, y + 18, fg);
    fb_put_pixel(x + 12, y + 18, fg);
    fb_put_pixel(x + 13, y + 18, fg);
    fb_put_pixel(x + 14, y + 18, fg);
    fb_put_pixel(x + 15, y + 18, fg);
    fb_put_pixel(x + 16, y + 18, fg);
    fb_put_pixel(x + 17, y + 18, fg);
    fb_put_pixel(x + 18, y + 18, fg);
    fb_put_pixel(x + 11, y + 19, fg);
    fb_put_pixel(x + 12, y + 19, fg);
    fb_put_pixel(x + 13, y + 19, fg);
    fb_put_pixel(x + 14, y + 19, fg);
    fb_put_pixel(x + 15, y + 19, fg);
    fb_put_pixel(x + 16, y + 19, fg);
    fb_put_pixel(x + 17, y + 19, fg);
    fb_put_pixel(x + 18, y + 19, fg);
    fb_put_pixel(x + 19, y + 19, fg);
    fb_put_pixel(x + 12, y + 20, fg);
    fb_put_pixel(x + 13, y + 20, fg);
    fb_put_pixel(x + 14, y + 20, fg);
    fb_put_pixel(x + 15, y + 20, fg);
    fb_put_pixel(x + 16, y + 20, fg);
    fb_put_pixel(x + 17, y + 20, fg);
    fb_put_pixel(x + 18, y + 20, fg);
    fb_put_pixel(x + 19, y + 20, fg);
    fb_put_pixel(x + 20, y + 20, fg);
    fb_put_pixel(x + 13, y + 21, fg);
    fb_put_pixel(x + 14, y + 21, fg);
    fb_put_pixel(x + 15, y + 21, fg);
    fb_put_pixel(x + 16, y + 21, fg);
    fb_put_pixel(x + 17, y + 21, fg);
    fb_put_pixel(x + 18, y + 21, fg);
    fb_put_pixel(x + 19, y + 21, fg);
    fb_put_pixel(x + 20, y + 21, fg);
    fb_put_pixel(x + 21, y + 21, fg);
    fb_put_pixel(x + 14, y + 22, fg);
    fb_put_pixel(x + 15, y + 22, fg);
    fb_put_pixel(x + 16, y + 22, fg);
    fb_put_pixel(x + 17, y + 22, fg);
    fb_put_pixel(x + 18, y + 22, fg);
    fb_put_pixel(x + 19, y + 22, fg);
    fb_put_pixel(x + 20, y + 22, fg);
    fb_put_pixel(x + 21, y + 22, fg);
    fb_put_pixel(x + 22, y + 22, fg);
    fb_put_pixel(x + 15, y + 23, fg);
    fb_put_pixel(x + 16, y + 23, fg);
    fb_put_pixel(x + 17, y + 23, fg);
    fb_put_pixel(x + 18, y + 23, fg);
    fb_put_pixel(x + 19, y + 23, fg);
    fb_put_pixel(x + 20, y + 23, fg);
    fb_put_pixel(x + 21, y + 23, fg);
    fb_put_pixel(x + 22, y + 23, fg);
    fb_put_pixel(x + 23, y + 23, fg);
}

static void fb_draw_taskbar(u32 x, u32 y, u32 w, u32 h) {
    fb_put_rect(x, y, w, h, 0x000000);
    fb_put_hline(x, y, w, 0x555555);
    fb_put_vline(x, y, h, 0x555555);
    fb_put_hline(x, y + h - 1, w, 0x555555);
    fb_put_vline(x + w - 1, y, h, 0x555555);
}

static void fb_draw_title_bar(u32 x, u32 y, u32 w, const char* title, bool active) {
    u32 bg = active ? 0x000000 : 0x555555;
    u32 fg = 0xFFFFFF;
    fb_put_rect(x, y, w, 20, bg);
    fb_draw_string(title, x + 8, y + 4, fg);
}

void gui_init(void) {
    for (int i = 0; i < MAX_WINDOWS; i++) {
        windows[i].flags = 0;
        windows[i].id = -1;
    }
    window_count = 0;
    active_window = -1;
    vga_clear();
}

void gui_set_mode(int mode) {
    (void)mode;
}

void gui_clear(u8 color) {
    u32 rgb = attr_to_rgb(VGA_ATTR(color, VGA_BLACK));
    if (using_framebuffer) {
        fb_put_rect(0, 0, fb.width, fb.height, rgb);
    } else {
        u8 attr = VGA_ATTR(VGA_LIGHT_GREY, VGA_BLACK);
        u16 pixel = (u16)((u16)attr << 8) | ' ';
        for (int i = 0; i < VGA_WIDTH * VGA_HEIGHT; i++) {
            vga_buffer[i] = pixel;
        }
    }
}

void gui_clear_area(u32 x, u32 y, u32 w, u32 h, u8 color) {
    u32 rgb = attr_to_rgb(VGA_ATTR(color, VGA_BLACK));
    if (using_framebuffer) {
        fb_put_rect(x * 8, y * 16, w * 8, h * 16, rgb);
    } else {
        u8 attr = VGA_ATTR(VGA_BLACK, color);
        u16 pixel = (u16)((u16)attr << 8) | ' ';
        for (u32 py = y; py < y + h && py < VGA_HEIGHT; py++) {
            for (u32 px = x; px < x + w && px < VGA_WIDTH; px++) {
                vga_buffer[py * VGA_WIDTH + px] = pixel;
            }
        }
    }
}

void gui_draw_rect(u32 x, u32 y, u32 w, u32 h, u8 color) {
    gui_clear_area(x, y, w, h, color);
}

void gui_draw_rect_filled(u32 x, u32 y, u32 w, u32 h, u8 color) {
    gui_draw_rect(x, y, w, h, color);
}

void gui_draw_border(u32 x, u32 y, u32 w, u32 h, u8 color, int style) {
    (void)style;
    if (using_framebuffer) {
        u32 rgb = attr_to_rgb(VGA_ATTR(color, VGA_BLACK));
        fb_put_hline(x * 8, y * 16, w * 8, rgb);
        fb_put_hline(x * 8, (y + h - 1) * 16, w * 8, 0x444444);
        fb_put_vline(x * 8, y * 16, h * 16, rgb);
        fb_put_vline((x + w - 1) * 8, y * 16, h * 16, 0x444444);
    } else {
        u8 attr = VGA_ATTR(color, VGA_BLACK);
        u16 pixel = (u16)((u16)attr << 8) | '+';
        for (u32 i = x; i < x + w && i < VGA_WIDTH; i++) {
            vga_buffer[y * VGA_WIDTH + i] = pixel;
            vga_buffer[(y + h - 1) * VGA_WIDTH + i] = pixel;
        }
        for (u32 i = y; i < y + h && i < VGA_HEIGHT; i++) {
            vga_buffer[i * VGA_WIDTH + x] = pixel;
            vga_buffer[i * VGA_WIDTH + x + w - 1] = pixel;
        }
    }
}

void gui_draw_line_h(u32 x, u32 y, u32 w, u8 color) {
    (void)x; (void)y; (void)w; (void)color;
}

void gui_draw_line_v(u32 x, u32 y, u32 h, u8 color) {
    (void)x; (void)y; (void)h; (void)color;
}

void gui_draw_char(char c, u32 x, u32 y, u8 attr) {
    if (using_framebuffer) {
        u32 fg = attr_to_rgb(attr);
        u32 bg = attr_to_rgb(VGA_ATTR(VGA_BLACK, (attr >> 4) & 0x0F));
        fb_put_char(c, x * 8, y * 16, fg, bg);
    } else {
        if (x < VGA_WIDTH && y < VGA_HEIGHT) {
            vga_buffer[y * VGA_WIDTH + x] = (u16)((u16)attr << 8) | (u8)c;
        }
    }
}

void gui_draw_text(const char* text, u32 x, u32 y, u8 attr) {
    if (!text) return;
    if (using_framebuffer) {
        u32 fg = attr_to_rgb(attr);
        u32 bg = attr_to_rgb(VGA_ATTR(VGA_BLACK, (attr >> 4) & 0x0F));
        u32 pos = 0;
        while (*text && x + pos < fb.width / 8 && y < fb.height / 16) {
            fb_put_char(*text, (x + pos) * 8, y * 16, fg, bg);
            text++;
            pos++;
        }
    } else {
        u32 pos = 0;
        while (*text && x + pos < VGA_WIDTH && y < VGA_HEIGHT) {
            vga_buffer[y * VGA_WIDTH + (x + pos)] = (u16)((u16)attr << 8) | (u8)*text;
            text++;
            pos++;
        }
    }
}

void gui_draw_text_centered(const char* text, u32 x, u32 y, u32 w, u8 attr) {
    if (!text) return;
    u32 len = 0;
    const char* p = text;
    while (*p++) len++;
    
    u32 start_x = x;
    if (len < w) {
        start_x = x + (w - len) / 2;
    }
    gui_draw_text(text, start_x, y, attr);
}

int gui_create_window(const char* title, u32 x, u32 y, u32 w, u32 h) {
    if (window_count >= MAX_WINDOWS) return -1;
    if (w < 8 || h < 4) return -1;

    int id = window_count++;
    window_t *win = &windows[id];

    kstrncpy(win->title, title ? title : "Window", 63);
    win->title[63] = '\0';
    win->x = x;
    win->y = y;
    win->width = w;
    win->height = h;
    win->bg_color = GUI_WHITE;
    win->fg_color = GUI_BLACK;
    win->border_color = GUI_DKGRAY;
    win->title_color = GUI_BLACK;
    win->flags = WIN_VISIBLE | WIN_ACTIVE | WIN_BORDER;
    win->border_style = WIN_BORDER_SINGLE;
    win->title_align = TITLE_LEFT;
    win->id = id;

    if (active_window < 0) {
        active_window = id;
    }

    return id;
}

void gui_draw_window(int id) {
    if (id < 0 || id >= MAX_WINDOWS) return;
    window_t *win = &windows[id];
    if (!(win->flags & WIN_VISIBLE)) return;

    u32 px = win->x * 8;
    u32 py = win->y * 16;
    u32 pw = win->width * 8;
    u32 ph = win->height * 16;
    
    fb_put_rect(px, py, pw, ph, 0x0000AA);
    fb_put_rect(px + 4, py + 16, pw - 8, ph - 20, 0x000000);
}

void gui_redraw_all(void) {
    gui_clear(GUI_BLACK);
    
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (windows[i].flags & WIN_VISIBLE) {
            gui_draw_window(i);
        }
    }
    
    gui_draw_mouse();
}

void gui_set_active_window(int id) {
    if (id < 0 || id >= MAX_WINDOWS) return;
    if (!(windows[id].flags & WIN_VISIBLE)) return;

    if (active_window >= 0 && active_window < MAX_WINDOWS) {
        windows[active_window].flags &= ~WIN_ACTIVE;
    }

    active_window = id;
    windows[id].flags |= WIN_ACTIVE;
    gui_draw_window(id);
}

void gui_close_window(int id) {
    if (id < 0 || id >= MAX_WINDOWS) return;
    
    windows[id].flags = 0;
    windows[id].id = -1;

    if (active_window == id) {
        active_window = -1;
        for (int i = window_count - 1; i >= 0; i--) {
            if (windows[i].flags & WIN_VISIBLE) {
                active_window = i;
                windows[i].flags |= WIN_ACTIVE;
                break;
            }
        }
    }

    gui_redraw_all();
}

void gui_move_window(int id, u32 new_x, u32 new_y) {
    if (id < 0 || id >= MAX_WINDOWS) return;
    window_t *win = &windows[id];
    win->x = new_x;
    win->y = new_y;
    gui_draw_window(id);
}

void gui_resize_window(int id, u32 new_w, u32 new_h) {
    if (id < 0 || id >= MAX_WINDOWS) return;
    if (new_w < 8 || new_h < 4) return;
    
    window_t *win = &windows[id];
    gui_clear_area(win->x, win->y, win->width, win->height, GUI_WHITE);
    win->width = new_w;
    win->height = new_h;
    gui_draw_window(id);
}

int gui_get_active_window(void) {
    return active_window;
}

int gui_find_window(int x, int y) {
    for (int i = window_count - 1; i >= 0; i--) {
        window_t *win = &windows[i];
        if (!(win->flags & WIN_VISIBLE)) continue;
        
        if (x >= (int)win->x && x < (int)(win->x + win->width) &&
            y >= (int)win->y && y < (int)(win->y + win->height)) {
            return i;
        }
    }
    return -1;
}

void gui_draw_mouse(void) {
    if (!using_framebuffer) return;
    
    int mx = mouse.x;
    int my = mouse.y;
    
    if (mx < 0 || mx >= (int)fb.width || my < 0 || my >= (int)fb.height) return;
    
    fb_draw_cursor(mx, my);
}

void gui_move_mouse(int x, int y) {
    u32 max_x = using_framebuffer ? fb.width : VGA_WIDTH;
    u32 max_y = using_framebuffer ? fb.height : VGA_HEIGHT;
    
    if (x < 0) x = 0;
    if (x >= (int)max_x) x = max_x - 1;
    if (y < 0) y = 0;
    if (y >= (int)max_y) y = max_y - 1;
    
    mouse.x = x;
    mouse.y = y;
    
    gui_draw_mouse();
}

void gui_mouse_click(int button) {
    if (!using_framebuffer) return;
    
    int mx = mouse.x;
    int my = mouse.y;
    
    for (int i = MAX_WINDOWS - 1; i >= 0; i--) {
        if (!(windows[i].flags & WIN_VISIBLE)) continue;
        
        window_t* win = &windows[i];
        u32 win_px = win->x * 8;
        u32 win_py = win->y * 16;
        u32 win_pw = win->width * 8;
        u32 win_ph = win->height * 16;
        
        if (mx >= (int)win_px && mx < (int)(win_px + win_pw) &&
            my >= (int)win_py && my < (int)(win_py + win_ph)) {
            
            if (my < (int)(win_py + 20) && mx >= (int)win_px && mx < (int)(win_px + 16)) {
                gui_close_window(i);
                return;
            }
            
            if (active_window != i) {
                gui_set_active_window(i);
            }
            
            win->flags |= WIN_DRAGGING;
            return;
        }
    }
}

void gui_mouse_release(int button) {
    (void)button;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        windows[i].flags &= ~WIN_DRAGGING;
    }
    gui_redraw_all();
}

void gui_mouse_drag(int dx, int dy) {
    if (active_window < 0) return;
    window_t* win = &windows[active_window];
    
    if (win->flags & WIN_DRAGGING) {
        int new_x = (int)win->x + dx / 8;
        int new_y = (int)win->y + dy / 16;
        
        if (new_x < 0) new_x = 0;
        if (new_y < 0) new_y = 0;
        
        u32 max_x = using_framebuffer ? fb.width / 8 - win->width : VGA_WIDTH;
        u32 max_y = using_framebuffer ? fb.height / 16 - win->height : VGA_HEIGHT;
        
        if (new_x >= (int)max_x) new_x = max_x - 1;
        if (new_y >= (int)max_y) new_y = max_y - 1;
        
        win->x = new_x;
        win->y = new_y;
        
        gui_draw_window(active_window);
    }
}

mouse_state_t* gui_get_mouse(void) {
    return &mouse;
}

void gui_draw_desktop(void) {
    if (using_framebuffer) {
        fb_put_rect(0, 0, fb.width, fb.height, 0x000000);
    }
}

void gui_draw_status_bar(void) {
    if (!using_framebuffer) return;
    
    u32 y = fb.height - 24;
    fb_put_rect(0, y, fb.width, 24, 0x000000);
    fb_put_hline(0, y, fb.width, 0x555555);
    
    fb_draw_string(" Ready ", 8, y + 6, 0xFFFFFF);
    
    char pos[32];
    pos[0] = '\0';
    int i = 0;
    u32 val = mouse.x;
    if (val == 0) pos[i++] = '0';
    while (val > 0) { pos[i++] = '0' + (val % 10); val /= 10; }
    pos[i] = '\0';
    fb_draw_string("Mouse: ", fb.width - 120, y + 6, 0xFFFFFF);
    fb_draw_string(pos, fb.width - 60, y + 6, 0xFFFFFF);
}

void gui_main_loop(void) {
    vga_clear();
    vga_putln("Pinex Desktop Environment", ATTR_INFO);
    vga_putln("Initializing GUI...", ATTR_DEFAULT);
    
    gui_init();
    
    gui_clear(GUI_BLACK);
    gui_draw_desktop();
    
    int term1 = gui_create_window("Terminal", 20, 30, 60, 35);
    int term2 = gui_create_window("Editor", 90, 50, 55, 30);
    int calc = gui_create_window("Calculator", 150, 80, 40, 25);
    
    if (term1 >= 0) {
        gui_set_active_window(term1);
    }
    
    gui_redraw_all();
    
    mouse_init();
    
    int last_mx = -1, last_my = -1;
    
    while (1) {
        mouse_handle_irq();
        if (mouse_has_packet()) {
            mouse_packet_t pkt;
            mouse_get_packet(&pkt);
            
            if (mouse.left) {
                if (last_mx >= 0 && last_my >= 0) {
                    int dx = mouse.x - last_mx;
                    int dy = mouse.y - last_my;
                    gui_mouse_drag(dx, dy);
                }
                gui_mouse_click(0);
            } else {
                gui_mouse_release(0);
            }
            
            gui_move_mouse(mouse.x, mouse.y);
            
            last_mx = mouse.x;
            last_my = mouse.y;
        }
        __asm__ volatile("wfi");
    }
}