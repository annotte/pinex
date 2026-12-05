#include "gui.h"
#include "gfx.h"
#include "vga.h"
#include <keyboard.h>
#include <mouse.h>
#include <timer.h>
#include <rtc.h>
#include <string.h>
#include <syscall.h>
#include "bmp.h"
#include "../../include/types.h"
#include "../../kernel/font/font_data.h"
#include "term_shm.h"

static window_t windows[MAX_WINDOWS];

/* встроенный терминал (объявление до gui_draw_window) */
static int  g_term_win = -1;
/* разделяемая память для буфера терминала */
static struct term_shm *g_term_shm = 0;

/* ---- pty: gui держит acsh как дочерний процесс и перекачивает ввод/вывод
 * через два pipe-а (всё в ring-3, ничего в ядре). oba конца неблокирующие,
 * чтобы главный цикл gui никогда не блокировался на пайпе. ---- */
static void gdlog(const char *s);
static void term_write_buf(const char *buf, long n);   /* определена ниже */
#define S_FCNTL 54
#define S_DUP2  61
#define S_PIPE  52
#define O_NONBLOCK 0x0004
#define F_SETFL 4
static long g_acsh_pid = -1;    /* pid запущенного /bin/acsh, или -1 */
static int  g_pts_in_w  = -1;   /* gui -> acsh stdin */
static int  g_pts_out_r = -1;   /* acsh stdout -> gui */

static void gui_pts_teardown(void) {
    if (g_acsh_pid > 0) syscall(SYS_KILL, g_acsh_pid, 9, 0);
    if (g_pts_in_w  >= 0) syscall(SYS_CLOSE, g_pts_in_w,  0, 0);
    if (g_pts_out_r >= 0) syscall(SYS_CLOSE, g_pts_out_r, 0, 0);
    g_acsh_pid = -1;
    g_pts_in_w  = -1;
    g_pts_out_r = -1;
}

/* Запустить acsh как pty. Возвращает 0 при успехе. */
static int gui_pts_start(void) {
    gdlog("pts: begin\n");
    int in[2], out[2];
    if (syscall(S_PIPE, (long)in, 0, 0) < 0) return -1;
    gdlog("pts: pipe in ok\n");
    if (syscall(S_PIPE, (long)out, 0, 0) < 0) {
        syscall(SYS_CLOSE, in[0], 0, 0);
        syscall(SYS_CLOSE, in[1], 0, 0);
        return -1;
    }
    gdlog("pts: pipe out ok\n");
    long pid = syscall(SYS_FORK, 0, 0, 0);
    gdlog("pts: fork done\n");
    if (pid == 0) {
        /* дочерний процесс: подцепить pipe-ы на 0/1/2 и запустить acsh */
        gdlog("pts: child dup2\n");
        syscall(S_DUP2, in[0], 0);
        syscall(S_DUP2, out[1], 1);
        syscall(S_DUP2, out[1], 2);
        syscall(SYS_CLOSE, in[0], 0, 0);  syscall(SYS_CLOSE, in[1], 0, 0);
        syscall(SYS_CLOSE, out[0], 0, 0); syscall(SYS_CLOSE, out[1], 0, 0);
        gdlog("pts: child exec acsh\n");
        syscall(SYS_EXEC, (long)"/bin/acsh", 0, 0);
        gdlog("pts: child exec FAILED\n");
        syscall(SYS_EXIT, 1, 0, 0);
        for (;;) {}
    }
    if (pid < 0) {
        gdlog("pts: fork returned <0\n");
        syscall(SYS_CLOSE, in[0], 0, 0);  syscall(SYS_CLOSE, in[1], 0, 0);
        syscall(SYS_CLOSE, out[0], 0, 0); syscall(SYS_CLOSE, out[1], 0, 0);
        return -1;
    }
    /* родитель (gui): держим in[1] (пишем клавиши) и out[0] (читаем вывод) */
    syscall(SYS_CLOSE, in[0], 0, 0);
    syscall(SYS_CLOSE, out[1], 0, 0);
    /* out[0] — неблокирующий read (чтобы drain не блокировал gui) */
    syscall(S_FCNTL, out[0], F_SETFL, O_NONBLOCK);
    gdlog("pts: parent fcntl out ok\n");
    /* in[1] — тоже неблокирующий write, но сохраняя бит PIPE_WRITE_END:
       F_SETFL перезаписывает flags целиком, поэтому читаем и делаем OR */
    {
        long fl = syscall(S_FCNTL, in[1], 3, 0);   /* F_GETFL */
        syscall(S_FCNTL, in[1], F_SETFL, fl | O_NONBLOCK);
    }
    gdlog("pts: parent fcntl in ok\n");
    g_pts_in_w  = in[1];
    g_pts_out_r = out[0];
    g_acsh_pid  = (long)pid;
    gdlog("pts: ready\n");
    return 0;
}

/* Передать нажатие клавиши acsh (его echo и вывод придёт обратно по pipe). */
static void gui_pts_send_key(char k) {
    if (g_pts_in_w < 0) return;

    const char *seq = 0;
    char one = k;
    switch ((unsigned char)k) {
        case KBD_ARROW_UP:    seq = "\033[A"; break;
        case KBD_ARROW_DOWN:  seq = "\033[B"; break;
        case KBD_ARROW_RIGHT: seq = "\033[C"; break;
        case KBD_ARROW_LEFT:  seq = "\033[D"; break;
        case KBD_HOME:        seq = "\033[H"; break;
        case KBD_END:         seq = "\033[F"; break;
        case KBD_DELETE:      seq = "\033[3~"; break;
        case KBD_INSERT:      seq = "\033[2~"; break;
        case KBD_PAGEUP:      seq = "\033[5~"; break;
        case KBD_PAGEDOWN:    seq = "\033[6~"; break;
        default:
            if (k == '\r') one = '\n';
            syscall(SYS_WRITE, g_pts_in_w, (long)&one, 1);
            return;
    }
    syscall(SYS_WRITE, g_pts_in_w, (long)seq, strlen(seq));
}

/* Слить весь доступный вывод acsh в буфер терминала (неблокирующе).
 * Возвращает 0, если acsh ещё жив; -1, если acsh вышел (EOF). */
static int gui_pts_drain(void) {
    static int logged = 0;
    if (!logged) { gdlog("drain: first\n"); logged = 1; }
    if (g_pts_out_r < 0) {
        if (!logged) { gdlog("drain: no fd\n"); logged = 1; }
        return 0;
    }
    char buf[256];
    for (;;) {
        long n = syscall(SYS_READ, g_pts_out_r, (long)buf, sizeof(buf));
        if (n == -1) return -1;      /* EOF: writer (acsh) закрыл */
        if (n <= 0) break;           /* O_NONBLOCK: данных пока нет */
        term_write_buf(buf, (long)n);
    }
    return 0;
}


/* Отладочный лог ТОЛЬКО в COM1: писать в /dev/tty0 нельзя — это
 * переключает видеокарту в текстовый режим и «убивает» графику GUI
 * (см. тот же комментарий в gterm.c). Раньше gdlog писал в fd=2, а
 * fd 0/1/2 — это ГЛОБАЛЬНАЯ консоль /dev/tty0 (общая на всю ОС, а не
 * per-process!), поэтому каждый вызов gdlog() рисовал текст прямо
 * поверх рабочего стола GUI и «замораживал» картинку на этом кадре. */
static long g_dlog_fd = -1;
static void gdlog(const char *s) {
    if (g_dlog_fd < 0) g_dlog_fd = syscall(SYS_OPEN, (long)"/dev/com1", 0, 0);
    if (g_dlog_fd >= 0) syscall(SYS_WRITE, g_dlog_fd, (long)s, strlen(s));
}
static void gui_draw_terminal(int id);
static int window_count = 0;
static int active_window = -1;

static volatile u16* vga_buffer = VGA_BASE;

static int last_mouse_x = -1;
static int last_mouse_y = -1;
static bool last_mouse_left = false;
static bool mouse_initialized = false;
static bool cursor_drawn = false;

/* Курсор: растровая картинка (g_cursor_w * g_cursor_h u32, младший байт =
   альфа: 0 = прозрачно). Загружается из /gui/cursor.bmp; при отсутствии
   используется встроенная стрелка. Чтобы заменить курсор — положите свой
   .bmp в userspace/gui/cursor.bmp и пересоберите (он эмбеддится в /gui/cursor.bmp). */
static u32* g_cursor_img = NULL;
static int   g_cursor_w = 24;
static int   g_cursor_h = 24;
static u32*  g_cursor_bg = NULL;   /* сохранённый фон под курсором */

static u32 last_win_x = 0;
static u32 last_win_y = 0;
static bool win_moving = false;

/* Stage 1 graphics backend: GUI drawing is now routed through one
   surface object. The framebuffer remains the only backend for now. */
static gfx_surface_t g_gfx = {0};

static void gui_dirty_reset(void) {
    gfx_dirty_reset(&g_gfx);
}

static void gui_mark_dirty(int x, int y, int w, int h) {
    if (!using_framebuffer) return;
    gfx_mark_dirty(&g_gfx, x, y, w, h);
}

static void gui_mark_dirty_full(void) {
    if (!using_framebuffer) return;
    gfx_mark_dirty_full(&g_gfx);
}

/* ---- clipping: all drawing goes through fb_put_pixel, so a clip rect
       there restricts every higher-level primitive to a region ---- */
static int  clip_x0, clip_y0, clip_x1, clip_y1;
static bool clip_valid = false;

static void gui_set_clip(int x, int y, int w, int h) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > (int)fb.width)  w = (int)fb.width  - x;
    if (y + h > (int)fb.height) h = (int)fb.height - y;
    if (w <= 0 || h <= 0) { clip_valid = false; return; }
    clip_x0 = x; clip_y0 = y; clip_x1 = x + w; clip_y1 = y + h;
    clip_valid = true;
}

static void gui_clear_clip(void) { clip_valid = false; }

extern mouse_state_t mouse;

static void fb_save_cursor_bg(u32 x, u32 y) {
    u32 *backbuf = gfx_backbuffer(&g_gfx);
    if (!using_framebuffer || !backbuf || !g_cursor_bg) return;
    for (u32 py = 0; py < (u32)g_cursor_h && y + py < gfx_height(&g_gfx); py++) {
        for (u32 px = 0; px < (u32)g_cursor_w && x + px < gfx_width(&g_gfx); px++) {
            g_cursor_bg[(u64)py * g_cursor_w + px] =
                backbuf[(u64)(y + py) * gfx_width(&g_gfx) + (x + px)];
        }
    }
}

static void fb_restore_cursor_bg(u32 x, u32 y) {
    u32 *backbuf = gfx_backbuffer(&g_gfx);
    if (!using_framebuffer || !backbuf || !g_cursor_bg) return;
    for (u32 py = 0; py < (u32)g_cursor_h && y + py < gfx_height(&g_gfx); py++) {
        for (u32 px = 0; px < (u32)g_cursor_w && x + px < gfx_width(&g_gfx); px++) {
            backbuf[(u64)(y + py) * gfx_width(&g_gfx) + (x + px)] =
                g_cursor_bg[(u64)py * g_cursor_w + px];
        }
    }
    gfx_mark_dirty(&g_gfx, (int)x, (int)y, g_cursor_w, g_cursor_h);
}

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

static u32 gui_color_to_rgb(u8 color) {
    static const u32 gui_colors[16] = {
        0x000000, 0x0000AA, 0x00AA00, 0x00AAAA,
        0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
        0x555555, 0x5555FF, 0x55FF55, 0x55FFFF,
        0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
    };
    return gui_colors[color & 0x0F];
}

static void fb_put_pixel(u32 x, u32 y, u32 color) {
    if (!using_framebuffer) return;
    if (clip_valid && (x < (u32)clip_x0 || x >= (u32)clip_x1 ||
                        y < (u32)clip_y0 || y >= (u32)clip_y1)) return;
    gfx_put_pixel(&g_gfx, x, y, color);
}

static void gui_present(void) {
    if (!using_framebuffer) return;
    gfx_present(&g_gfx);
}

static void fb_put_rect(u32 x, u32 y, u32 w, u32 h, u32 color) {
    if (!using_framebuffer) return;
    for (u32 py = y; py < y + h && py < fb.height; py++) {
        for (u32 px = x; px < x + w && px < fb.width; px++) {
            fb_put_pixel(px, py, color);
        }
    }
}

static bool fb_in_rounded(int xx, int yy, int w, int h, int r) {
    if (xx < 0 || yy < 0 || xx >= w || yy >= h) return false;
    int cx, cy;
    if (xx < r && yy < r)                { cx = r;     cy = r; }
    else if (xx >= w - r && yy < r)      { cx = w - r; cy = r; }
    else if (xx < r && yy >= h - r)      { cx = r;     cy = h - r; }
    else if (xx >= w - r && yy >= h - r) { cx = w - r; cy = h - r; }
    else return true;
    int dx = xx - cx, dy = yy - cy;
    return (dx * dx + dy * dy) <= r * r;
}

static void fb_fill_rounded(int x, int y, int w, int h, int r, u32 color) {
    if (!using_framebuffer) return;
    for (int py = 0; py < h; py++)
        for (int px = 0; px < w; px++)
            if (fb_in_rounded(px, py, w, h, r))
                fb_put_pixel((u32)(x + px), (u32)(y + py), color);
}

static void fb_draw_rounded_border(int x, int y, int w, int h, int r, u32 color) {
    if (!using_framebuffer) return;
    for (int py = 0; py < h; py++) {
        for (int px = 0; px < w; px++) {
            if (!fb_in_rounded(px, py, w, h, r)) continue;
            bool edge = !fb_in_rounded(px - 1, py, w, h, r)
                     || !fb_in_rounded(px + 1, py, w, h, r)
                     || !fb_in_rounded(px, py - 1, w, h, r)
                     || !fb_in_rounded(px, py + 1, w, h, r);
            if (edge)
                fb_put_pixel((u32)(x + px), (u32)(y + py), color);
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

static void fb_restore_cursor_area(u32 x, u32 y) {
    fb_restore_cursor_bg(x, y);
}

static void fb_draw_cursor(u32 x, u32 y) {
    if (!g_cursor_img) return;
    for (int dy = 0; dy < g_cursor_h; dy++) {
        u32 yy = y + (u32)dy;
        if (yy >= gfx_height(&g_gfx)) break;
        for (int dx = 0; dx < g_cursor_w; dx++) {
            u32 xx = x + (u32)dx;
            if (xx >= gfx_width(&g_gfx)) break;
            u32 p = g_cursor_img[(u64)dy * g_cursor_w + dx];
            u8 a = (u8)(p >> 24);
            if (!a) continue;                 /* прозрачный пиксель */
            fb_put_pixel(xx, yy, p & 0xFFFFFF);
        }
    }
}

/* Встроенная стрелка (фолбэк, если /gui/cursor.bmp недоступен). */
static void gui_cursor_build_default(void) {
    int w = 24, h = 24;
    g_cursor_img = (u32*)kmalloc((u64)w * h * 4);
    g_cursor_bg  = (u32*)kmalloc((u64)w * h * 4);
    g_cursor_w = w; g_cursor_h = h;
    for (u64 i = 0; i < (u64)w * h; i++) g_cursor_img[i] = 0;   /* альфа 0 */
    static const u8 arrow[][2] = {
        {0,0},{0,1},{1,1},{0,2},{2,2},{0,3},{3,3},{0,4},{4,4},
        {0,5},{1,5},{2,5},{3,5},{4,5},{0,6},{4,6},{0,7},{3,7},
        {0,8},{2,8},{0,9},{1,9},{0,10}
    };
    for (u64 i = 0; i < sizeof(arrow) / sizeof(arrow[0]); i++) {
        u32 dx = arrow[i][0], dy = arrow[i][1];
        g_cursor_img[(u64)dy * w + dx] = 0xFF000000;   /* чёрный, непрозрачный */
    }
}

/* Загружает курсор из /gui/cursor.bmp (BMP 24/32 bpp).
   32-битный BMP: прозрачность по альфа-каналу.
   24/16/8-битный BMP: прозрачным считается цвет пикселя (0,0). */
static bool gui_cursor_load_bmp(void) {
    int fd = open("/gui/cursor.bmp", 0);
    if (fd < 0) return false;

    u8*  buf = NULL;
    u32  cap = 0, len = 0;
    u8   tmp[4096];
    long n;
    while ((n = read(fd, tmp, sizeof(tmp))) > 0) {
        if (len + (u32)n > cap) {
            cap = (len + (u32)n + 4095u) & ~4095u;
            u8* nb = (u8*)kmalloc(cap);
            if (buf) { memcpy(nb, buf, len); kfree(buf); }
            buf = nb;
        }
        memcpy(buf + len, tmp, (u64)n);
        len += (u32)n;
    }
    close(fd);
    if (!buf || len < 54) { if (buf) kfree(buf); return false; }

    bmp_image_t img;
    if (bmp_load(buf, len, &img) != 0) { kfree(buf); return false; }

    int w = (int)img.width, h = (int)img.height;
    if (w <= 0 || h <= 0 || w > 256 || h > 256) { kfree(buf); return false; }

    u8  bpp_bytes = (u8)(img.bpp / 8);
    u32 row_size  = ((img.bpp * img.width + 31) / 32) * 4;

    u32 key = 0;
    if (img.bpp != 32) {
        u32 po = img.offset;
        key = (buf[po] | (buf[po + 1] << 8) | (buf[po + 2] << 16)) & 0xFFFFFF;
    }

    u32* pixels = (u32*)kmalloc((u64)w * h * 4);
    for (int y = 0; y < h; y++) {
        u32 src_y = img.top_down ? (u32)y : (u32)(h - 1 - y);
        for (int x = 0; x < w; x++) {
            u32 po = img.offset + src_y * row_size + (u32)x * bpp_bytes;
            u8 b = buf[po], g = buf[po + 1], r = buf[po + 2];
            u32 rgb = ((u32)r << 16) | ((u32)g << 8) | b;
            u8  a = 255;
            if (img.bpp == 32) a = buf[po + 3];
            else if (rgb == key) a = 0;
            pixels[(u64)y * w + x] = (rgb & 0xFFFFFF) | ((u32)a << 24);
        }
    }
    kfree(buf);

    if (g_cursor_img) kfree(g_cursor_img);
    if (g_cursor_bg)  kfree(g_cursor_bg);
    g_cursor_img = pixels;
    g_cursor_bg  = (u32*)kmalloc((u64)w * h * 4);
    g_cursor_w = w; g_cursor_h = h;
    return true;
}

static void gui_cursor_init(void) {
    gui_cursor_build_default();   /* фолбэк */
    gui_cursor_load_bmp();        /* перезаписывает, если /gui/cursor.bmp есть */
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
    gui_cursor_init();
    vga_clear();
}

void gui_set_mode(int mode) {
    (void)mode;
}

void gui_clear(u8 color) {
    u32 rgb = gui_color_to_rgb(color);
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
    u32 rgb = gui_color_to_rgb(color);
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

    int r = 10;
    if (pw / 2 < r) r = (int)(pw / 2);
    if (ph / 2 < r) r = (int)(ph / 2);
    if (r < 1) r = 1;

    fb_fill_rounded((int)px, (int)py, (int)pw, (int)ph, r, 0xFFFFFF);

    fb_draw_rounded_border((int)px, (int)py, (int)pw, (int)ph, r, 0x000000);

    fb_draw_string(win->title, px + 4, py + 4, 0x000000);

    fb_put_char('X', px + pw - 12, py + 4, 0x000000, 0xFFFFFF);

    if (id == g_term_win) gui_draw_terminal(id);
}

#define GTERM_ICON_X 16
#define GTERM_ICON_Y 40
#define GTERM_ICON_W 72
#define GTERM_ICON_H 60

static void gui_draw_terminal_icon(void) {
    if (!using_framebuffer) return;
    int x = GTERM_ICON_X, y = GTERM_ICON_Y, w = GTERM_ICON_W, h = GTERM_ICON_H;
    fb_put_rect(x, y, w, h, 0x202030);
    fb_put_hline(x, y, w, 0x33AA33);
    fb_put_hline(x, y + h - 1, w, 0x33AA33);
    fb_put_vline(x, y, h, 0x33AA33);
    fb_put_vline(x + w - 1, y, h, 0x33AA33);
    fb_draw_string("Term", x + 16, y + 8, 0xFFFFFF);
}

/* ===================== GUI terminal / VT100 ===================== */
#define TERM_COLS 120
#define TERM_ROWS 200

typedef struct {
    unsigned char ch;
    unsigned char fg;
    unsigned char bg;
    unsigned char flags;
} term_cell_t;

#define TERM_CELL_BOLD       0x01
#define TERM_CELL_REVERSE    0x02
#define TERM_DEFAULT_FG      7
#define TERM_DEFAULT_BG      0
#define TERM_FLAG_WIDE       0x04

static term_cell_t g_term_main[TERM_ROWS][TERM_COLS];
static term_cell_t g_term_alt[TERM_ROWS][TERM_COLS];
static term_cell_t (*g_term_screen)[TERM_COLS] = g_term_main;
static int   g_term_r = 0, g_term_c = 0;
static int   g_term_prow = 0, g_term_pcol = 0;
static int   g_term_saved_r = 0, g_term_saved_c = 0;
static int   g_term_alt_saved_r = 0, g_term_alt_saved_c = 0;
static int   g_term_alt_saved_top = 0, g_term_alt_saved_bottom = TERM_ROWS - 1;
static int   g_term_saved_top = 0, g_term_saved_bottom = TERM_ROWS - 1;
static int   g_term_scroll_top = 0;
static int   g_term_scroll_bottom = TERM_ROWS - 1;
static unsigned char g_term_fg = TERM_DEFAULT_FG;
static unsigned char g_term_bg = TERM_DEFAULT_BG;
static unsigned char g_term_flags = 0;
static int   g_term_insert_mode = 0;
static int   g_term_cursor_visible = 1;
static int   g_term_redraw_pending = 1;
static int   g_term_dirty_full = 1;
static unsigned char g_term_dirty_rows[TERM_ROWS];
static unsigned char g_term_dirty_c0[TERM_ROWS];
static unsigned char g_term_dirty_c1[TERM_ROWS];
static int   g_term_view_start_row = -1;
static int   g_term_view_cols = 0;
static int   g_term_view_rows = 0;
static int   g_term_alt_active = 0;
static char  g_term_input[256];
static int   g_term_inlen = 0;
static char  g_term_cmd[256];
static char *g_term_argv[33];
#define TERM_OUT "/tmp/gterm_out"

/* Dirty tracking for the logical terminal grid. */
static void term_dirty_reset(void) {
    for (int r = 0; r < TERM_ROWS; r++) {
        g_term_dirty_rows[r] = 0;
        g_term_dirty_c0[r] = 0;
        g_term_dirty_c1[r] = 0;
    }
    g_term_dirty_full = 0;
    g_term_redraw_pending = 0;
}

static void term_dirty_all(void) {
    g_term_dirty_full = 1;
    g_term_redraw_pending = 1;
    g_term_view_start_row = -1;
}

static void term_dirty_cell(int row, int c0, int c1) {
    if (row < 0 || row >= TERM_ROWS) return;
    if (c0 < 0) c0 = 0;
    if (c1 >= TERM_COLS) c1 = TERM_COLS - 1;
    if (c0 > c1) return;
    if (!g_term_dirty_rows[row]) {
        g_term_dirty_rows[row] = 1;
        g_term_dirty_c0[row] = (unsigned char)c0;
        g_term_dirty_c1[row] = (unsigned char)c1;
    } else {
        if (c0 < g_term_dirty_c0[row]) g_term_dirty_c0[row] = (unsigned char)c0;
        if (c1 > g_term_dirty_c1[row]) g_term_dirty_c1[row] = (unsigned char)c1;
    }
    g_term_redraw_pending = 1;
}

static void term_dirty_row(int row) { term_dirty_cell(row, 0, TERM_COLS - 1); }

static void term_dirty_rows_range(int top, int bottom) {
    if (top < 0) top = 0;
    if (bottom >= TERM_ROWS) bottom = TERM_ROWS - 1;
    if (top > bottom) return;
    for (int r = top; r <= bottom; r++) term_dirty_row(r);
}

static void term_dirty_cursor(int row, int col) {
    if (row < 0 || row >= TERM_ROWS) return;
    if (col < 0) col = 0;
    if (col >= TERM_COLS) col = TERM_COLS - 1;
    term_dirty_cell(row, col, col);
}

static int term_streq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (*a == *b);
}

static term_cell_t term_blank_cell(void) {
    term_cell_t x;
    x.ch = ' ';
    x.fg = TERM_DEFAULT_FG;
    x.bg = TERM_DEFAULT_BG;
    x.flags = 0;
    return x;
}

static term_cell_t term_current_blank(void) {
    term_cell_t x;
    x.ch = ' ';
    x.fg = g_term_fg;
    x.bg = g_term_bg;
    x.flags = g_term_flags;
    return x;
}

static void term_fill_row(int row) {
    if (row < 0 || row >= TERM_ROWS) return;
    term_cell_t b = term_current_blank();
    for (int c = 0; c < TERM_COLS; c++) g_term_screen[row][c] = b;
}

static void term_clear_active_screen(void) {
    term_dirty_all();
    term_cell_t b = term_current_blank();
    for (int r = 0; r < TERM_ROWS; r++)
        for (int c = 0; c < TERM_COLS; c++)
            g_term_screen[r][c] = b;
    g_term_r = 0;
    g_term_c = 0;
}

static void term_clear(void) {
    term_dirty_all();
    for (int r = 0; r < TERM_ROWS; r++) {
        term_cell_t b = term_blank_cell();
        for (int c = 0; c < TERM_COLS; c++) {
            g_term_main[r][c] = b;
            g_term_alt[r][c] = b;
        }
    }
    g_term_screen = g_term_main;
    g_term_alt_active = 0;
    g_term_r = g_term_c = 0;
    g_term_prow = g_term_pcol = 0;
    g_term_saved_r = g_term_saved_c = 0;
    g_term_alt_saved_r = g_term_alt_saved_c = 0;
    g_term_alt_saved_top = 0;
    g_term_alt_saved_bottom = TERM_ROWS - 1;
    g_term_saved_top = 0;
    g_term_saved_bottom = TERM_ROWS - 1;
    g_term_scroll_top = 0;
    g_term_scroll_bottom = TERM_ROWS - 1;
    g_term_fg = TERM_DEFAULT_FG;
    g_term_bg = TERM_DEFAULT_BG;
    g_term_flags = 0;
    g_term_insert_mode = 0;
    g_term_cursor_visible = 1;
}

static void term_scroll_up_region(int top, int bottom, int count) {
    g_term_redraw_pending = 1;
    if (top < 0) top = 0;
    if (bottom >= TERM_ROWS) bottom = TERM_ROWS - 1;
    if (top > bottom) return;
    if (count < 1) count = 1;
    if (count > bottom - top + 1) count = bottom - top + 1;
    term_dirty_rows_range(top, bottom);
    for (int r = top; r <= bottom - count; r++)
        for (int c = 0; c < TERM_COLS; c++)
            g_term_screen[r][c] = g_term_screen[r + count][c];
    term_cell_t b = term_current_blank();
    for (int r = bottom - count + 1; r <= bottom; r++)
        for (int c = 0; c < TERM_COLS; c++)
            g_term_screen[r][c] = b;
}

static void term_scroll_down_region(int top, int bottom, int count) {
    g_term_redraw_pending = 1;
    if (top < 0) top = 0;
    if (bottom >= TERM_ROWS) bottom = TERM_ROWS - 1;
    if (top > bottom) return;
    if (count < 1) count = 1;
    if (count > bottom - top + 1) count = bottom - top + 1;
    term_dirty_rows_range(top, bottom);
    for (int r = bottom; r >= top + count; r--)
        for (int c = 0; c < TERM_COLS; c++)
            g_term_screen[r][c] = g_term_screen[r - count][c];
    term_cell_t b = term_current_blank();
    for (int r = top; r < top + count; r++)
        for (int c = 0; c < TERM_COLS; c++)
            g_term_screen[r][c] = b;
}

static void term_newline(void) {
    g_term_c = 0;
    if (g_term_r < g_term_scroll_top) {
        g_term_r = g_term_scroll_top;
        return;
    }
    if (g_term_r >= g_term_scroll_bottom) {
        term_scroll_up_region(g_term_scroll_top, g_term_scroll_bottom, 1);
        g_term_r = g_term_scroll_bottom;
        return;
    }
    g_term_r++;
}

static void term_putc(char c) {
    if (c == '\n') {
        int old_r = g_term_r;
        int old_c = g_term_c;
        term_newline();
        term_dirty_cursor(old_r, old_c);
        term_dirty_cursor(g_term_r, g_term_c);
        return;
    }
    if (c == '\r') {
        int old_c = g_term_c;
        g_term_c = 0;
        if (old_c != 0) {
            term_dirty_cursor(g_term_r, old_c);
            term_dirty_cursor(g_term_r, 0);
        }
        return;
    }
    if (c < 0x20 || c > 0x7E) return;

    if (g_term_r < 0) g_term_r = 0;
    if (g_term_r >= TERM_ROWS) g_term_r = TERM_ROWS - 1;

    if (g_term_c >= TERM_COLS) term_newline();
    if (g_term_c >= TERM_COLS) g_term_c = TERM_COLS - 1;

    int row = g_term_r;
    int col = g_term_c;
    if (g_term_insert_mode) {
        for (int c2 = TERM_COLS - 1; c2 > col; c2--)
            g_term_screen[row][c2] = g_term_screen[row][c2 - 1];
        term_dirty_cell(row, col, TERM_COLS - 1);
    }

    term_cell_t cell;
    cell.ch = (unsigned char)c;
    cell.fg = g_term_fg;
    cell.bg = g_term_bg;
    cell.flags = g_term_flags;
    g_term_screen[row][col] = cell;
    term_dirty_cell(row, col, col);

    if (g_term_c < TERM_COLS - 1) g_term_c++;
    else term_newline();
    term_dirty_cursor(row, col);
    term_dirty_cursor(g_term_r, g_term_c);
}

static void term_puts(const char *s) { while (*s) term_putc(*s++); }

static int term_clamp_row(int row) {
    if (row < 0) row = 0;
    if (row >= TERM_ROWS) row = TERM_ROWS - 1;
    return row;
}

static int term_clamp_col(int col) {
    if (col < 0) col = 0;
    if (col >= TERM_COLS) col = TERM_COLS - 1;
    return col;
}

/* ANSI / VT100 parser state. It survives across read() boundaries. */
static int term_ansi_state = 0;       /* 0 normal, 1 ESC, 2 CSI, 3 OSC */
static int term_ansi_private = 0;
static int term_ansi_params[16];
static int term_ansi_param_count = 0;
static int term_ansi_cur_param = 0;
static int term_ansi_have_param = 0;
static int term_ansi_osc_esc = 0;

static void term_ansi_reset(void) {
    term_ansi_state = 0;
    term_ansi_private = 0;
    term_ansi_param_count = 0;
    term_ansi_cur_param = 0;
    term_ansi_have_param = 0;
    term_ansi_osc_esc = 0;
}

static void term_ansi_begin_csi(void) {
    term_ansi_state = 2;
    term_ansi_private = 0;
    term_ansi_param_count = 0;
    term_ansi_cur_param = 0;
    term_ansi_have_param = 0;
}

static void term_ansi_push_param(void) {
    if (term_ansi_param_count < 16)
        term_ansi_params[term_ansi_param_count++] =
            term_ansi_have_param ? term_ansi_cur_param : 0;
    term_ansi_cur_param = 0;
    term_ansi_have_param = 0;
}

static int term_ansi_param(int index, int defval) {
    if (index < 0 || index >= term_ansi_param_count) return defval;
    return term_ansi_params[index] ? term_ansi_params[index] : defval;
}

static void term_erase_range(int row, int c0, int c1) {
    if (row < 0 || row >= TERM_ROWS) return;
    if (c0 < 0) c0 = 0;
    if (c1 >= TERM_COLS) c1 = TERM_COLS - 1;
    if (c0 > c1) return;
    term_cell_t b = term_current_blank();
    for (int c = c0; c <= c1; c++) g_term_screen[row][c] = b;
    term_dirty_cell(row, c0, c1);
}

static void term_erase_display(int mode) {
    if (mode == 2 || mode == 3) {
        term_clear_active_screen();
        return;
    }
    if (mode == 0) {
        term_erase_range(g_term_r, g_term_c, TERM_COLS - 1);
        for (int r = g_term_r + 1; r < TERM_ROWS; r++) term_erase_range(r, 0, TERM_COLS - 1);
    } else if (mode == 1) {
        for (int r = 0; r < g_term_r; r++) term_erase_range(r, 0, TERM_COLS - 1);
        term_erase_range(g_term_r, 0, g_term_c);
    }
}

static void term_erase_line(int mode) {
    if (mode == 0) term_erase_range(g_term_r, g_term_c, TERM_COLS - 1);
    else if (mode == 1) term_erase_range(g_term_r, 0, g_term_c);
    else if (mode == 2) term_erase_range(g_term_r, 0, TERM_COLS - 1);
}

static u32 term_palette_rgb(unsigned char idx) {
    static const u32 p[16] = {
        0x000000, 0x0000AA, 0x00AA00, 0x00AAAA,
        0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
        0x555555, 0x5555FF, 0x55FF55, 0x55FFFF,
        0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF
    };
    return p[idx & 0x0F];
}

static void term_set_sgr(void) {
    if (term_ansi_param_count == 0) {
        g_term_fg = TERM_DEFAULT_FG;
        g_term_bg = TERM_DEFAULT_BG;
        g_term_flags = 0;
        return;
    }
    for (int i = 0; i < term_ansi_param_count; i++) {
        int p = term_ansi_params[i];
        if (p == 0) {
            g_term_fg = TERM_DEFAULT_FG;
            g_term_bg = TERM_DEFAULT_BG;
            g_term_flags = 0;
        } else if (p == 1) {
            g_term_flags |= TERM_CELL_BOLD;
            if (g_term_fg < 8) g_term_fg += 8;
        } else if (p == 22) {
            g_term_flags &= (unsigned char)~TERM_CELL_BOLD;
            if (g_term_fg >= 8 && g_term_fg < 16) g_term_fg -= 8;
        } else if (p == 7) {
            g_term_flags |= TERM_CELL_REVERSE;
        } else if (p == 27) {
            g_term_flags &= (unsigned char)~TERM_CELL_REVERSE;
        } else if (p == 39) {
            g_term_fg = TERM_DEFAULT_FG;
        } else if (p == 49) {
            g_term_bg = TERM_DEFAULT_BG;
        } else if (p >= 30 && p <= 37) {
            g_term_fg = (unsigned char)(p - 30);
        } else if (p >= 40 && p <= 47) {
            g_term_bg = (unsigned char)(p - 40);
        } else if (p >= 90 && p <= 97) {
            g_term_fg = (unsigned char)(p - 90 + 8);
        } else if (p >= 100 && p <= 107) {
            g_term_bg = (unsigned char)(p - 100 + 8);
        }
    }
}

static void term_insert_chars(int count) {
    if (count < 1) count = 1;
    if (count > TERM_COLS - g_term_c) count = TERM_COLS - g_term_c;
    if (count <= 0) return;
    for (int c = TERM_COLS - 1; c >= g_term_c + count; c--)
        g_term_screen[g_term_r][c] = g_term_screen[g_term_r][c - count];
    term_cell_t b = term_current_blank();
    for (int c = g_term_c; c < g_term_c + count; c++) g_term_screen[g_term_r][c] = b;
    term_dirty_cell(g_term_r, g_term_c, TERM_COLS - 1);
}

static void term_delete_chars(int count) {
    if (count < 1) count = 1;
    if (count > TERM_COLS - g_term_c) count = TERM_COLS - g_term_c;
    if (count <= 0) return;
    for (int c = g_term_c; c + count < TERM_COLS; c++)
        g_term_screen[g_term_r][c] = g_term_screen[g_term_r][c + count];
    term_cell_t b = term_current_blank();
    for (int c = TERM_COLS - count; c < TERM_COLS; c++) g_term_screen[g_term_r][c] = b;
    term_dirty_cell(g_term_r, g_term_c, TERM_COLS - 1);
}

static void term_insert_lines(int count) {
    if (g_term_r < g_term_scroll_top || g_term_r > g_term_scroll_bottom) return;
    if (count < 1) count = 1;
    if (count > g_term_scroll_bottom - g_term_r + 1)
        count = g_term_scroll_bottom - g_term_r + 1;
    if (count <= 0) return;
    for (int r = g_term_scroll_bottom; r >= g_term_r + count; r--)
        for (int c = 0; c < TERM_COLS; c++)
            g_term_screen[r][c] = g_term_screen[r - count][c];
    term_cell_t b = term_current_blank();
    for (int r = g_term_r; r < g_term_r + count; r++)
        for (int c = 0; c < TERM_COLS; c++)
            g_term_screen[r][c] = b;
    term_dirty_rows_range(g_term_r, g_term_scroll_bottom);
}

static void term_delete_lines(int count) {
    if (g_term_r < g_term_scroll_top || g_term_r > g_term_scroll_bottom) return;
    if (count < 1) count = 1;
    if (count > g_term_scroll_bottom - g_term_r + 1)
        count = g_term_scroll_bottom - g_term_r + 1;
    if (count <= 0) return;
    for (int r = g_term_r; r + count <= g_term_scroll_bottom; r++)
        for (int c = 0; c < TERM_COLS; c++)
            g_term_screen[r][c] = g_term_screen[r + count][c];
    term_cell_t b = term_current_blank();
    for (int r = g_term_scroll_bottom - count + 1; r <= g_term_scroll_bottom; r++)
        for (int c = 0; c < TERM_COLS; c++)
            g_term_screen[r][c] = b;
    term_dirty_rows_range(g_term_r, g_term_scroll_bottom);
}

static void term_reply_cursor_position(void) {
    if (g_pts_in_w < 0) return;
    char out[32];
    int n = 0;
    out[n++] = '\033'; out[n++] = '[';
    int row = g_term_r + 1;
    int col = g_term_c + 1;
    char tmp[12]; int ti = 0;
    int v = row;
    do { tmp[ti++] = (char)('0' + (v % 10)); v /= 10; } while (v > 0);
    while (ti) out[n++] = tmp[--ti];
    out[n++] = ';';
    ti = 0; v = col;
    do { tmp[ti++] = (char)('0' + (v % 10)); v /= 10; } while (v > 0);
    while (ti) out[n++] = tmp[--ti];
    out[n++] = 'R';
    syscall(SYS_WRITE, g_pts_in_w, (long)out, n);
}

static void term_enter_alternate(void) {
    if (g_term_alt_active) return;
    g_term_alt_saved_r = g_term_r;
    g_term_alt_saved_c = g_term_c;
    g_term_alt_saved_top = g_term_scroll_top;
    g_term_alt_saved_bottom = g_term_scroll_bottom;
    g_term_saved_top = g_term_scroll_top;
    g_term_saved_bottom = g_term_scroll_bottom;
    g_term_screen = g_term_alt;
    g_term_alt_active = 1;
    g_term_scroll_top = 0;
    g_term_scroll_bottom = TERM_ROWS - 1;
    term_clear_active_screen();
    g_term_r = 0;
    g_term_c = 0;
}

static void term_leave_alternate(void) {
    if (!g_term_alt_active) return;
    term_dirty_all();
    g_term_screen = g_term_main;
    g_term_alt_active = 0;
    g_term_scroll_top = g_term_saved_top;
    g_term_scroll_bottom = g_term_saved_bottom;
    g_term_r = term_clamp_row(g_term_alt_saved_r);
    g_term_c = term_clamp_col(g_term_alt_saved_c);
}

static void term_ansi_execute(char final_char) {
    int old_r = g_term_r;
    int old_c = g_term_c;
    int old_cursor_visible = g_term_cursor_visible;
    g_term_redraw_pending = 1;
    if (term_ansi_have_param || term_ansi_param_count > 0)
        term_ansi_push_param();

    int p0 = term_ansi_param(0, 1);
    int p1 = term_ansi_param(1, 1);

    switch (final_char) {
        case 'A': g_term_r = term_clamp_row(g_term_r - p0); break;
        case 'B': g_term_r = term_clamp_row(g_term_r + p0); break;
        case 'C': case 'a': g_term_c = term_clamp_col(g_term_c + p0); break;
        case 'D': g_term_c = term_clamp_col(g_term_c - p0); break;
        case 'E': g_term_r = term_clamp_row(g_term_r + p0); g_term_c = 0; break;
        case 'F': g_term_r = term_clamp_row(g_term_r - p0); g_term_c = 0; break;
        case 'G': case '`': g_term_c = term_clamp_col(p0 - 1); break;
        case 'd': g_term_r = term_clamp_row(p0 - 1); break;
        case 'H': case 'f':
            g_term_r = term_clamp_row(p0 - 1);
            g_term_c = term_clamp_col(p1 - 1);
            break;
        case 'J': term_erase_display(term_ansi_param(0, 0)); break;
        case 'K': term_erase_line(term_ansi_param(0, 0)); break;
        case 'm': term_set_sgr(); break;
        case 's': g_term_saved_r = g_term_r; g_term_saved_c = g_term_c; break;
        case 'u': g_term_r = term_clamp_row(g_term_saved_r); g_term_c = term_clamp_col(g_term_saved_c); break;
        case 'P': term_delete_chars(p0); break;
        case '@': term_insert_chars(p0); break;
        case 'X': term_erase_range(g_term_r, g_term_c, g_term_c + p0 - 1); break;
        case 'L': term_insert_lines(p0); break;
        case 'M': term_delete_lines(p0); break;
        case 'S': term_scroll_up_region(g_term_scroll_top, g_term_scroll_bottom, p0); break;
        case 'T': term_scroll_down_region(g_term_scroll_top, g_term_scroll_bottom, p0); break;
        case 'r': {
            int top = term_ansi_param(0, 1) - 1;
            int bottom = term_ansi_param(1, TERM_ROWS) - 1;
            if (top < 0) top = 0;
            if (bottom >= TERM_ROWS) bottom = TERM_ROWS - 1;
            if (top < bottom) {
                g_term_scroll_top = top;
                g_term_scroll_bottom = bottom;
                g_term_r = g_term_scroll_top;
                g_term_c = 0;
            }
            break;
        }
        case 'h':
            if (term_ansi_private) {
                for (int i = 0; i < term_ansi_param_count; i++) {
                    int p = term_ansi_params[i];
                    if (p == 25) g_term_cursor_visible = 1;
                    else if (p == 1049 || p == 1047 || p == 47) term_enter_alternate();
                }
            } else {
                for (int i = 0; i < term_ansi_param_count; i++)
                    if (term_ansi_params[i] == 4) g_term_insert_mode = 1;
            }
            break;
        case 'l':
            if (term_ansi_private) {
                for (int i = 0; i < term_ansi_param_count; i++) {
                    int p = term_ansi_params[i];
                    if (p == 25) g_term_cursor_visible = 0;
                    else if (p == 1049 || p == 1047 || p == 47) term_leave_alternate();
                }
            } else {
                for (int i = 0; i < term_ansi_param_count; i++)
                    if (term_ansi_params[i] == 4) g_term_insert_mode = 0;
            }
            break;
        case 'g': break;
        case 'n':
            if (term_ansi_param(0, 0) == 6) term_reply_cursor_position();
            break;
        case 'q': break;
        default: break;
    }
    if (old_r != g_term_r || old_c != g_term_c) {
        term_dirty_cursor(old_r, old_c);
        term_dirty_cursor(g_term_r, g_term_c);
    }
    if (old_cursor_visible != g_term_cursor_visible)
        term_dirty_cursor(g_term_r, g_term_c);
    term_ansi_reset();
}

static void term_process_output_char(unsigned char ch) {
    if (term_ansi_state == 0) {
        if (ch == 0x1B) { term_ansi_state = 1; return; }
        if (ch == '\t') {
            int next = ((g_term_c / 8) + 1) * 8;
            if (next >= TERM_COLS) next = TERM_COLS - 1;
            while (g_term_c < next) term_putc(' ');
            return;
        }
        if (ch == '\b') {
            int old_c = g_term_c;
            if (g_term_c > 0) g_term_c--;
            term_dirty_cursor(g_term_r, old_c);
            term_dirty_cursor(g_term_r, g_term_c);
            return;
        }
        if (ch == '\a') return;
        if (ch == 0x0B) {
            int old_r = g_term_r;
            g_term_r = term_clamp_row(g_term_r + 1);
            term_dirty_cursor(old_r, g_term_c);
            term_dirty_cursor(g_term_r, g_term_c);
            return;
        }
        if (ch == 0x0C) { term_clear_active_screen(); return; }
        if (ch == '\r' || ch == '\n' || (ch >= 0x20 && ch <= 0x7E)) {
            term_putc((char)ch);
        }
        return;
    }

    if (term_ansi_state == 1) {
        if (ch == '[') { term_ansi_begin_csi(); return; }
        if (ch == ']') { term_ansi_state = 3; term_ansi_osc_esc = 0; return; }
        if (ch == '7') { g_term_saved_r = g_term_r; g_term_saved_c = g_term_c; term_ansi_reset(); return; }
        if (ch == '8') { g_term_r = term_clamp_row(g_term_saved_r); g_term_c = term_clamp_col(g_term_saved_c); term_ansi_reset(); return; }
        if (ch == 'c') { term_clear(); term_ansi_reset(); return; }
        if (ch == 'D') { term_newline(); term_ansi_reset(); return; }
        if (ch == 'M') { if (g_term_r == g_term_scroll_top) term_scroll_down_region(g_term_scroll_top, g_term_scroll_bottom, 1); else if (g_term_r > 0) g_term_r--; term_ansi_reset(); return; }
        if (ch == 'E') { term_newline(); term_ansi_reset(); return; }
        if (ch == 'H') { term_ansi_reset(); return; }
        term_ansi_reset();
        return;
    }

    if (term_ansi_state == 3) {
        if (term_ansi_osc_esc) {
            if (ch == '\\') term_ansi_reset();
            else term_ansi_osc_esc = 0;
            return;
        }
        if (ch == '\a') { term_ansi_reset(); return; }
        if (ch == 0x1B) { term_ansi_osc_esc = 1; return; }
        return;
    }

    if (ch == '?' && term_ansi_param_count == 0 && !term_ansi_have_param) {
        term_ansi_private = 1;
        return;
    }
    if (ch >= '0' && ch <= '9') {
        int digit = (int)(ch - '0');
        if (term_ansi_cur_param <= 1000000) {
            term_ansi_cur_param = term_ansi_cur_param * 10 + digit;
            if (term_ansi_cur_param > 1000000) term_ansi_cur_param = 1000000;
        }
        term_ansi_have_param = 1;
        return;
    }
    if (ch == ';') { term_ansi_push_param(); return; }
    if (ch >= 0x40 && ch <= 0x7E) { term_ansi_execute((char)ch); return; }
    /* Intermediate bytes and malformed sequences are ignored safely. */
}

static void term_write_buf(const char *buf, long n) {
    if (!buf || n <= 0) return;
    for (long i = 0; i < n; i++) term_process_output_char((unsigned char)buf[i]);
}

static void term_prompt(void) {
}

static void term_backspace(void) {
    if (g_term_r < g_term_prow) return;
    if (g_term_r == g_term_prow && g_term_c <= g_term_pcol) return;
    if (g_term_c == 0) {
        if (g_term_r == 0) return;
        g_term_r--; g_term_c = TERM_COLS - 1;
    } else g_term_c--;
    g_term_screen[g_term_r][g_term_c] = term_current_blank();
    term_dirty_cursor(g_term_r, g_term_c);
}

static int term_tokenize(char *buf) {
    int argc = 0;
    char *in = buf;
    while (*in && argc < 32) {
        while (*in == ' ' || *in == '\t') in++;
        if (!*in) break;
        g_term_argv[argc++] = in;
        while (*in && *in != ' ' && *in != '\t') in++;
        if (*in) *in++ = 0;
    }
    g_term_argv[argc] = 0;
    return argc;
}

static int term_path_lookup(const char *cmd, char *out, unsigned long outsz) {
    if (!cmd || !cmd[0]) return -1;
    if (cmd[0] == '/') {
        unsigned long i = 0;
        while (cmd[i] && i < outsz - 1) { out[i] = cmd[i]; i++; }
        out[i] = 0; return 0;
    }
    char full[160];
    unsigned long l = 0;
    const char *p = "/bin/";
    while (p[l]) { full[l] = p[l]; l++; }
    unsigned long k = 0;
    while (cmd[k] && l < sizeof(full) - 1) { full[l++] = cmd[k++]; }
    full[l] = 0;
    struct stat st;
    if (syscall(SYS_STAT, (long)full, (long)&st, 0) == 0) {
        unsigned long i = 0;
        while (full[i] && i < outsz - 1) { out[i] = full[i]; i++; }
        out[i] = 0; return 0;
    }
    return -1;
}

static void term_run_external(char *path) {
    long pid = syscall(1, 0, 0, 0);
    if (pid == 0) {
        syscall(SYS_CLOSE, 1, 0, 0);
        syscall(SYS_OPEN, (long)TERM_OUT, O_WRONLY | O_CREAT | O_TRUNC, 0);
        syscall(SYS_CLOSE, 2, 0, 0);
        syscall(SYS_OPEN, (long)TERM_OUT, O_WRONLY | O_CREAT | O_APPEND, 0);
        syscall(SYS_EXEC, (long)path, (long)g_term_argv, 0);
        const char *e = "gterm: command failed\n";
        unsigned long n = 0; while (e[n]) n++;
        syscall(SYS_WRITE, 2, (long)e, n);
        syscall(0, 1, 0, 0);
    }
    for (;;) {
        long r = syscall(27, pid, 0, 0);
        if (r != 0) break;
        for (volatile int j = 0; j < 100000; j++);
    }
    long fd = syscall(SYS_OPEN, (long)TERM_OUT, O_RDONLY, 0);
    if (fd >= 0) {
        char buf[256];
        long n;
        while ((n = syscall(SYS_READ, fd, (long)buf, 256)) > 0) term_puts(buf);
        syscall(SYS_CLOSE, fd, 0, 0);
    }
}

static void term_do_command(void) {
    unsigned long i = 0;
    while (g_term_input[i] && i < 255) { g_term_cmd[i] = g_term_input[i]; i++; }
    g_term_cmd[i] = 0;

    int argc = term_tokenize(g_term_cmd);
    if (argc == 0) return;
    char *cmd = g_term_argv[0];

    if (term_streq(cmd, "exit") || term_streq(cmd, "logout")) {
        /* закрываем окно терминала, а не весь gui */
        if (g_term_win >= 0) {
            gui_close_window(g_term_win);
            g_term_win = -1;
        }
        return;
    } else if (term_streq(cmd, "clear") || term_streq(cmd, "cls")) {
        term_clear(); return;
    } else if (term_streq(cmd, "help")) {
        term_puts("GUI terminal. builtins: help clear exit echo\n");
        return;
    } else if (term_streq(cmd, "echo")) {
        for (int a = 1; a < argc; a++) {
            term_puts(g_term_argv[a]);
            if (a + 1 < argc) term_putc(' ');
        }
        term_putc('\n'); return;
    }

    char full[160];
    if (term_path_lookup(cmd, full, sizeof(full)) == 0) term_run_external(full);
    else { term_puts("gterm: "); term_puts(cmd); term_puts(": command not found\n"); }
}

static void term_handle_key(char k) {
    if (k == '\n') {
        term_putc('\n');
        g_term_input[g_term_inlen] = 0;
        term_do_command();
        g_term_inlen = 0;
        term_prompt();
    } else if (k == '\b' || k == 0x7F) {
        if (g_term_inlen > 0) { g_term_inlen--; term_backspace(); }
    } else if (k == 3) {
        term_puts("^C\n"); g_term_inlen = 0; term_prompt();
    } else if (k >= 0x20 && k <= 0x7E) {
        if (g_term_inlen < 255) { g_term_input[g_term_inlen++] = k; term_putc(k); }
    }
}

/* Запустить графический терминал (/bin/gterm) поверх рабочего стола.
 * gterm сам поднимает acsh как pty и перекачивает ввод/вывод; gui на время
 * его работы приостанавливается и ждёт завершения, затем перерисовывает
 * рабочий стол. Это заменяет старый встроенный терминал. */
/* Открыть встроенный графический терминал (окно внутри GUI).
 * Логика как в KernixOS: буфер терминала принадлежит gui, клавиатуру
 * читает главный цикл gui, команды запускаются дочерними процессами,
 * их вывод попадает в окно через /tmp/gterm_out. */
static void gui_open_terminal(void) {
    /* если окно закрыли крестиком — создаём заново */
    if (g_term_win >= 0 && (windows[g_term_win].flags & WIN_VISIBLE)) return;

    int w = 84, h = 28;
    int max_w = (int)fb.width / 8 - 4;
    int max_h = (int)fb.height / 16 - 6;
    if (w > max_w) w = max_w;
    if (h > max_h) h = max_h;
    if (w < 12) w = 12;
    if (h < 8) h = 8;
    int x = ((int)fb.width / 8 - w) / 2;
    int y = ((int)fb.height / 16 - h) / 3;
    if (x < 1) x = 1;
    if (y < 1) y = 1;

    g_term_win = gui_create_window("Terminal", x, y, w, h);
    if (g_term_win < 0) return;

    g_term_inlen = 0;
    term_clear();

    /* запустить acsh как pty (ввод/вывод через два pipe-а) */
    if (g_acsh_pid < 0) {
        if (gui_pts_start() == 0) {
            gdlog("gui: acsh started\n");
        } else {
            gdlog("gui: acsh start FAILED\n");
            term_puts("pty start failed; built-in terminal only.\n");
        }
    }
    term_prompt();
}

static void gui_launch_terminal(void) {
    /* повторный клик — закрыть существующий терминал */
    if (g_term_win >= 0 && (windows[g_term_win].flags & WIN_VISIBLE)) {
        gui_pts_teardown();
        gui_close_window(g_term_win);
        g_term_win = -1;
        return;
    }
    /* иначе — открыть новое окно */
    gui_open_terminal();
}

static void fb_fill_term_rect_fast(u32 *bb, u32 screen_w,
                                   int x, int y, int w, int h, u32 color) {
    if (w <= 0 || h <= 0) return;
    for (int py = 0; py < h; py++) {
        u32 *row = bb + (u64)(y + py) * screen_w + (u32)x;
        for (int px = 0; px < w; px++) row[px] = color;
    }
}

static void fb_draw_term_cell_fast(u32 *bb, u32 screen_w,
                                   int x, int y, term_cell_t cell) {
    u32 fg = term_palette_rgb(cell.fg);
    u32 bg = term_palette_rgb(cell.bg);
    if (cell.flags & TERM_CELL_BOLD && cell.fg < 8)
        fg = term_palette_rgb((unsigned char)(cell.fg + 8));
    if (cell.flags & TERM_CELL_REVERSE) { u32 t = fg; fg = bg; bg = t; }
    const u8 *glyph = font8x16[cell.ch ? cell.ch : ' '];
    u32 *dst = bb + (u64)y * screen_w + (u32)x;
    for (u32 py = 0; py < 16; py++) {
        u32 *row = dst + (u64)py * screen_w;
        u8 bits = glyph[py];
        row[0] = (bits & 0x80) ? fg : bg;
        row[1] = (bits & 0x40) ? fg : bg;
        row[2] = (bits & 0x20) ? fg : bg;
        row[3] = (bits & 0x10) ? fg : bg;
        row[4] = (bits & 0x08) ? fg : bg;
        row[5] = (bits & 0x04) ? fg : bg;
        row[6] = (bits & 0x02) ? fg : bg;
        row[7] = (bits & 0x01) ? fg : bg;
    }
}

static void fb_draw_term_cursor_fast(u32 *bb, u32 screen_w,
                                     int x, int y, term_cell_t cell) {
    u32 fg = term_palette_rgb(cell.fg);
    u32 bg = term_palette_rgb(cell.bg);
    if (cell.flags & TERM_CELL_BOLD && cell.fg < 8)
        fg = term_palette_rgb((unsigned char)(cell.fg + 8));
    if (cell.flags & TERM_CELL_REVERSE) { u32 t = fg; fg = bg; bg = t; }

    if (cell.ch && cell.ch != ' ') {
        const u8 *glyph = font8x16[cell.ch];
        u32 *dst = bb + (u64)y * screen_w + (u32)x;
        for (u32 py = 0; py < 16; py++) {
            u32 *row = dst + (u64)py * screen_w;
            u8 bits = glyph[py];
            row[0] = (bits & 0x80) ? bg : fg;
            row[1] = (bits & 0x40) ? bg : fg;
            row[2] = (bits & 0x20) ? bg : fg;
            row[3] = (bits & 0x10) ? bg : fg;
            row[4] = (bits & 0x08) ? bg : fg;
            row[5] = (bits & 0x04) ? bg : fg;
            row[6] = (bits & 0x02) ? bg : fg;
            row[7] = (bits & 0x01) ? bg : fg;
        }
    } else {
        fb_fill_term_rect_fast(bb, screen_w, x, y, 8, 16, fg);
    }
}

static void gui_draw_terminal(int id) {
    if (!using_framebuffer || !gfx_is_ready(&g_gfx)) return;
    window_t *win = &windows[id];
    int px = (int)win->x * 8, py = (int)win->y * 16;
    int pw = (int)win->width * 8, ph = (int)win->height * 16;
    int pad_x = 8, pad_top = 26, pad_bot = 4;
    int bx = px + pad_x, by = py + pad_top;
    int cols = (pw - pad_x - pad_bot) / 8;
    int rows = (ph - pad_top - pad_bot) / 16;
    if (cols > TERM_COLS) cols = TERM_COLS;
    if (rows > TERM_ROWS) rows = TERM_ROWS;
    if (cols <= 0 || rows <= 0) return;
    u32 *bb = gfx_backbuffer(&g_gfx);
    u32 screen_w = gfx_width(&g_gfx);
    if (!bb || !screen_w) return;

    int start_row = g_term_r - rows + 1;
    if (start_row < 0) start_row = 0;
    if (start_row + rows > TERM_ROWS) start_row = TERM_ROWS - rows;
    if (start_row < 0) start_row = 0;

    fb_fill_term_rect_fast(bb, screen_w, bx, by, cols * 8, rows * 16, 0x000000);
    for (int di = 0; di < rows; di++) {
        int sr = start_row + di;
        for (int c = 0; c < cols; c++) {
            term_cell_t cell = g_term_screen[sr][c];
            if (cell.ch == ' ' && cell.bg == TERM_DEFAULT_BG && cell.flags == 0) continue;
            fb_draw_term_cell_fast(bb, screen_w, bx + c * 8, by + di * 16, cell);
        }
    }
    if (g_term_cursor_visible && g_term_r >= start_row &&
        g_term_r < start_row + rows && g_term_c >= 0 && g_term_c < cols) {
        int di = g_term_r - start_row;
        fb_draw_term_cursor_fast(bb, screen_w,
                                 bx + g_term_c * 8,
                                 by + di * 16,
                                 g_term_screen[g_term_r][g_term_c]);
    }

    g_term_view_start_row = start_row;
    g_term_view_cols = cols;
    g_term_view_rows = rows;
}

static void gui_draw_terminal_dirty(int id) {
    if (!using_framebuffer || !gfx_is_ready(&g_gfx)) return;
    window_t *win = &windows[id];
    int px = (int)win->x * 8, py = (int)win->y * 16;
    int pw = (int)win->width * 8, ph = (int)win->height * 16;
    int pad_x = 8, pad_top = 26, pad_bot = 4;
    int bx = px + pad_x, by = py + pad_top;
    int cols = (pw - pad_x - pad_bot) / 8;
    int rows = (ph - pad_top - pad_bot) / 16;
    if (cols > TERM_COLS) cols = TERM_COLS;
    if (rows > TERM_ROWS) rows = TERM_ROWS;
    if (cols <= 0 || rows <= 0) return;
    u32 *bb = gfx_backbuffer(&g_gfx);
    u32 screen_w = gfx_width(&g_gfx);
    if (!bb || !screen_w) return;

    int start_row = g_term_r - rows + 1;
    if (start_row < 0) start_row = 0;
    if (start_row + rows > TERM_ROWS) start_row = TERM_ROWS - rows;
    if (start_row < 0) start_row = 0;

    if (g_term_dirty_full || g_term_view_start_row != start_row ||
        g_term_view_cols != cols || g_term_view_rows != rows) {
        gui_draw_terminal(id);
        return;
    }

    for (int di = 0; di < rows; di++) {
        int sr = start_row + di;
        if (!g_term_dirty_rows[sr]) continue;
        int c0 = g_term_dirty_c0[sr];
        int c1 = g_term_dirty_c1[sr];
        if (c0 < 0) c0 = 0;
        if (c1 >= cols) c1 = cols - 1;
        if (c0 > c1) continue;

        int rx = bx + c0 * 8;
        int ry = by + di * 16;
        int rw = (c1 - c0 + 1) * 8;
        fb_fill_term_rect_fast(bb, screen_w, rx, ry, rw, 16, 0x000000);
        for (int c = c0; c <= c1; c++) {
            term_cell_t cell = g_term_screen[sr][c];
            if (cell.ch == ' ' && cell.bg == TERM_DEFAULT_BG && cell.flags == 0) continue;
            fb_draw_term_cell_fast(bb, screen_w, bx + c * 8, ry, cell);
        }
    }

    if (g_term_cursor_visible && g_term_r >= start_row &&
        g_term_r < start_row + rows && g_term_c >= 0 && g_term_c < cols) {
        int di = g_term_r - start_row;
        fb_draw_term_cursor_fast(bb, screen_w,
                                 bx + g_term_c * 8,
                                 by + di * 16,
                                 g_term_screen[g_term_r][g_term_c]);
    }

    g_term_view_start_row = start_row;
    g_term_view_cols = cols;
    g_term_view_rows = rows;
}

void gui_redraw_all(void) {
    gui_mark_dirty_full();
    if (cursor_drawn && last_mouse_x >= 0 && last_mouse_y >= 0) {
        fb_restore_cursor_bg(last_mouse_x, last_mouse_y);
        cursor_drawn = false;
    }
    
    gui_clear(GUI_BLUE);

    gui_draw_terminal_icon();

    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (windows[i].flags & WIN_VISIBLE) {
            gui_draw_window(i);
        }
    }
    
    gui_draw_top_bar();
    //gui_draw_status_bar();
    
    gui_draw_mouse();
}

void gui_redraw_windows_only(void) {
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (windows[i].flags & WIN_VISIBLE) {
            gui_draw_window(i);
        }
    }
}

void gui_redraw_all_no_clear(void) {
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (windows[i].flags & WIN_VISIBLE) {
            gui_draw_window(i);
        }
    }
    gui_draw_top_bar();
   // gui_draw_status_bar();
}

/* Recomposite only the rectangle (x,y,w,h) in z-order. skip_id (or -1)
   is excluded (e.g. the window that is being moved away). Used by drag
   so we don't repaint the whole screen on every mouse packet. */
static void gui_redraw_region(int x, int y, int w, int h, int skip_id) {
    if (!using_framebuffer) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > (int)fb.width)  w = (int)fb.width  - x;
    if (y + h > (int)fb.height) h = (int)fb.height - y;
    if (w <= 0 || h <= 0) return;

    gui_set_clip(x, y, w, h);
    fb_put_rect((u32)x, (u32)y, (u32)w, (u32)h, 0x0000AA);   /* desktop */

    { int ix = GTERM_ICON_X, iy = GTERM_ICON_Y, iw = GTERM_ICON_W, ih = GTERM_ICON_H;
      if (x < ix + iw && y < iy + ih && x + w > ix && y + h > iy)
          gui_draw_terminal_icon(); }

    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (i == skip_id) continue;
        if (!(windows[i].flags & WIN_VISIBLE)) continue;
        window_t* win = &windows[i];
        int wx = (int)win->x * 8,  wy = (int)win->y * 16;
        int ww = (int)win->width * 8, wh = (int)win->height * 16;
        if (wx < x + w && wx + ww > x && wy < y + h && wy + wh > y) {
            gui_draw_window(i);
        }
    }
    if (y < 24) gui_draw_top_bar();
    //if (y + h > (int)fb.height - 24) gui_draw_status_bar();
    gui_clear_clip();
}

void gui_set_active_window(int id) {
    if (id < 0 || id >= MAX_WINDOWS) return;
    if (!(windows[id].flags & WIN_VISIBLE)) return;

    if (active_window >= 0 && active_window < MAX_WINDOWS) {
        windows[active_window].flags &= ~WIN_ACTIVE;
        gui_mark_dirty(windows[active_window].x * 8, windows[active_window].y * 16,
                       windows[active_window].width * 8, windows[active_window].height * 16);
    }

    active_window = id;
    windows[id].flags |= WIN_ACTIVE;
    gui_draw_window(id);
    gui_mark_dirty(windows[id].x * 8, windows[id].y * 16,
                   windows[id].width * 8, windows[id].height * 16);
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

static void fb_erase_window(u32 x, u32 y, u32 w, u32 h) {
    fb_put_rect(x * 8, y * 16, w * 8, h * 16, 0x0000AA);
}

void gui_move_window(int id, u32 new_x, u32 new_y) {
    if (id < 0 || id >= MAX_WINDOWS) return;
    window_t *win = &windows[id];
    
    u32 old_x = win->x;
    u32 old_y = win->y;
    
    fb_erase_window(old_x, old_y, win->width, win->height);
    
    win->x = new_x;
    win->y = new_y;
    if (id == g_term_win) term_dirty_all();
    gui_draw_window(id);
}

void gui_resize_window(int id, u32 new_w, u32 new_h) {
    if (id < 0 || id >= MAX_WINDOWS) return;
    if (new_w < 8 || new_h < 4) return;
    
    window_t *win = &windows[id];
    gui_clear_area(win->x, win->y, win->width, win->height, GUI_WHITE);
    win->width = new_w;
    win->height = new_h;
    if (id == g_term_win) term_dirty_all();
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
    
    if (cursor_drawn && last_mouse_x >= 0 && last_mouse_y >= 0) {
        fb_restore_cursor_bg(last_mouse_x, last_mouse_y);
        gui_mark_dirty(last_mouse_x, last_mouse_y, g_cursor_w, g_cursor_h);
    }
    
    fb_save_cursor_bg(mx, my);
    fb_draw_cursor(mx, my);
    gui_mark_dirty(mx, my, g_cursor_w, g_cursor_h);
    
    last_mouse_x = mx;
    last_mouse_y = my;
    cursor_drawn = true;

    gui_present();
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
    
    if (my < 24) {
        if (mx >= 6 && mx <= 65 && my >= 4 && my <= 21) {
            fb_draw_string(" Apps clicked! ", 80, 6, 0x000000);
            return;
        }
        return;
    }

    if (mx >= GTERM_ICON_X && mx < GTERM_ICON_X + GTERM_ICON_W &&
        my >= GTERM_ICON_Y && my < GTERM_ICON_Y + GTERM_ICON_H) {
        gui_launch_terminal();
        return;
    }

    for (int i = MAX_WINDOWS - 1; i >= 0; i--) {
        if (!(windows[i].flags & WIN_VISIBLE)) continue;
        
        window_t* win = &windows[i];
        u32 win_px = win->x * 8;
        u32 win_py = win->y * 16;
        u32 win_pw = win->width * 8;
        u32 win_ph = win->height * 16;
        
        if (mx >= (int)win_px && mx < (int)(win_px + win_pw) &&
            my >= (int)win_py && my < (int)(win_py + win_ph)) {
            
            if (my >= (int)win_py && my < (int)(win_py + 20) &&
                mx >= (int)(win_px + win_pw - 20) && mx < (int)(win_px + win_pw)) {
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
    gui_mark_dirty_full();
    for (int i = 0; i < MAX_WINDOWS; i++) {
        windows[i].flags &= ~WIN_DRAGGING;
    }
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (windows[i].flags & WIN_VISIBLE) {
            gui_draw_window(i);
        }
    }
    gui_draw_mouse();
}

static bool gui_drag_rect_overlap(int ax, int ay, int aw, int ah,
                                   int bx, int by, int bw, int bh) {
    return ax < bx + bw && ax + aw > bx &&
           ay < by + bh && ay + ah > by;
}

/*
 * Fast drag path:
 *   - only active when the moved window is isolated from other windows;
 *   - copies the already rendered window inside the backbuffer;
 *   - repaints only the strips exposed at the old position.
 *
 * This keeps terminal contents, ANSI colors, cursor state, rounded borders,
 * etc. exactly as rendered. We do not rebuild the window or its VT100 grid
 * during mouse motion.
 */
static bool gui_drag_can_blit(int id,
                              int old_px, int old_py,
                              int new_px, int new_py,
                              int pw, int ph) {
    if (!using_framebuffer) return false;
    if (pw <= 0 || ph <= 0) return false;

    int dx = new_px - old_px;
    int dy = new_py - old_py;

    /* A large jump means old/new rectangles do not overlap. The simple
       in-place copy path is intended for normal mouse packets. */
    if (dx >= pw || dx <= -pw || dy >= ph || dy <= -ph)
        return false;

    /* Never blit across the top system bar. */
    if (old_py < 24 || new_py < 24)
        return false;

    /* Never blit across the desktop terminal icon. */
    if (gui_drag_rect_overlap(old_px, old_py, pw, ph,
                              GTERM_ICON_X, GTERM_ICON_Y,
                              GTERM_ICON_W, GTERM_ICON_H))
        return false;

    if (gui_drag_rect_overlap(new_px, new_py, pw, ph,
                              GTERM_ICON_X, GTERM_ICON_Y,
                              GTERM_ICON_W, GTERM_ICON_H))
        return false;

    /* If another window intersects either position, the compositor must
       rebuild that region in z-order instead of blindly copying pixels. */
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (i == id) continue;
        if (!(windows[i].flags & WIN_VISIBLE)) continue;

        int wx = (int)windows[i].x * 8;
        int wy = (int)windows[i].y * 16;
        int ww = (int)windows[i].width * 8;
        int wh = (int)windows[i].height * 16;

        if (gui_drag_rect_overlap(old_px, old_py, pw, ph,
                                  wx, wy, ww, wh))
            return false;

        if (gui_drag_rect_overlap(new_px, new_py, pw, ph,
                                  wx, wy, ww, wh))
            return false;
    }

    return true;
}

static void gui_drag_blit(int old_px, int old_py,
                          int new_px, int new_py,
                          int pw, int ph) {
    u32 *backbuf = gfx_backbuffer(&g_gfx);
    u32 pitch_pixels = gfx_width(&g_gfx);

    if (!backbuf || pitch_pixels == 0) return;

    int dx = new_px - old_px;
    int dy = new_py - old_py;

    /*
     * The two rectangles overlap during a normal drag. Copy rows in the
     * direction of movement so the source is not overwritten before it is
     * read. memmove() handles horizontal overlap inside each row.
     */
    if (dy > 0) {
        for (int row = ph - 1; row >= 0; row--) {
            memmove(
                &backbuf[(u64)(new_py + row) * pitch_pixels + new_px],
                &backbuf[(u64)(old_py + row) * pitch_pixels + old_px],
                (u64)pw * sizeof(u32)
            );
        }
    } else {
        for (int row = 0; row < ph; row++) {
            memmove(
                &backbuf[(u64)(new_py + row) * pitch_pixels + new_px],
                &backbuf[(u64)(old_py + row) * pitch_pixels + old_px],
                (u64)pw * sizeof(u32)
            );
        }
    }

    /*
     * Old position is now exposed desktop. Only redraw the strips that
     * cannot belong to the new window.
     */
    if (dx > 0) {
        fb_put_rect((u32)old_px, (u32)old_py,
                    (u32)dx, (u32)ph, 0x0000AA);
    } else if (dx < 0) {
        fb_put_rect((u32)(old_px + pw + dx), (u32)old_py,
                    (u32)(-dx), (u32)ph, 0x0000AA);
    }

    if (dy > 0) {
        fb_put_rect((u32)old_px, (u32)old_py,
                    (u32)pw, (u32)dy, 0x0000AA);
    } else if (dy < 0) {
        fb_put_rect((u32)old_px, (u32)(old_py + ph + dy),
                    (u32)pw, (u32)(-dy), 0x0000AA);
    }

    gui_mark_dirty(old_px, old_py, pw, ph);
    gui_mark_dirty(new_px, new_py, pw, ph);
}

void gui_mouse_drag(int dx, int dy) {
    int drag_win = -1;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (windows[i].flags & WIN_DRAGGING) {
            drag_win = i;
            break;
        }
    }
    if (drag_win < 0) return;

    window_t* win = &windows[drag_win];
    int old_x = (int)win->x;
    int old_y = (int)win->y;

    int new_x = (int)win->x + dx / 8;
    int new_y = (int)win->y + dy / 16;

    if (new_x < 0) new_x = 0;
    if (new_y < 0) new_y = 0;

    u32 max_x = using_framebuffer ? fb.width / 8 - win->width : VGA_WIDTH;
    u32 max_y = using_framebuffer ? fb.height / 16 - win->height : VGA_HEIGHT;

    if (new_x >= (int)max_x) new_x = max_x - 1;
    if (new_y >= (int)max_y) new_y = max_y - 1;

    if (old_x == new_x && old_y == new_y) return;

    if (cursor_drawn && last_mouse_x >= 0 && last_mouse_y >= 0) {
        fb_restore_cursor_bg(last_mouse_x, last_mouse_y);
        cursor_drawn = false;
    }

    int pw = win->width * 8;
    int ph = win->height * 16;
    int old_px = old_x * 8, old_py = old_y * 16;
    int new_px = new_x * 8, new_py = new_y * 16;

    if (gui_drag_can_blit(drag_win,
                          old_px, old_py,
                          new_px, new_py,
                          pw, ph)) {
        /*
         * The window is already rendered. Move those pixels instead of
         * redrawing the terminal, borders and text.
         */
        gui_drag_blit(old_px, old_py, new_px, new_py, pw, ph);
        win->x = new_x;
        win->y = new_y;
    } else {
        /*
         * Overlap with another window/system UI: preserve the existing safe
         * compositor path.
         */
        gui_redraw_region(old_px, old_py, pw, ph, drag_win);

        win->x = new_x;
        win->y = new_y;

        gui_redraw_region(new_px, new_py, pw, ph, -1);

        gui_mark_dirty(old_px, old_py, pw, ph);
        gui_mark_dirty(new_px, new_py, pw, ph);
    }

    gui_draw_mouse();
}

mouse_state_t* gui_get_mouse(void) {
    return &mouse;
}

void gui_draw_desktop(void) {
    if (using_framebuffer) {
        fb_put_rect(0, 0, fb.width, fb.height, 0x0000AA);
    }
}

/*void gui_draw_status_bar(void) {
    if (!using_framebuffer) return;
    
    gui_mark_dirty(0, (int)fb.height - 24, (int)fb.width, 24);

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
}*/

void gui_draw_top_bar(void) {
    if (!using_framebuffer) return;
    
    gui_mark_dirty(0, 0, (int)fb.width, 24);

    u32 bar_height = 24;
    fb_put_rect(0, 0, fb.width, bar_height, 0xFFFFFF);
    
    fb_put_hline(0, bar_height - 1, fb.width, 0x000000);
    
    fb_draw_string(" Apps ", 8, 6, 0x000000);
    
    fb_put_hline(6, 4, 60, 0x000000);
    fb_put_hline(6, 21, 60, 0x000000);
    fb_put_vline(6, 4, 18, 0x000000);
    fb_put_vline(65, 4, 18, 0x000000);
    
    rtc_time_t t;
    rtc_read(&t);
    
    char date_str[32];
    date_str[0] = '0' + (t.day / 10);
    date_str[1] = '0' + (t.day % 10);
    date_str[2] = '.';
    date_str[3] = '0' + (t.month / 10);
    date_str[4] = '0' + (t.month % 10);
    date_str[5] = '.';
    date_str[6] = '0' + ((t.year % 100) / 10);
    date_str[7] = '0' + (t.year % 10);
    date_str[8] = ' ';
    date_str[9] = '0' + (t.hour / 10);
    date_str[10] = '0' + (t.hour % 10);
    date_str[11] = ':';
    date_str[12] = '0' + (t.minute / 10);
    date_str[13] = '0' + (t.minute % 10);
    date_str[14] = ':';
    date_str[15] = '0' + (t.second / 10);
    date_str[16] = '0' + (t.second % 10);
    date_str[17] = '\0';
    
    fb_draw_string(date_str, fb.width - 160, 6, 0x000000);
}

/* ring-3: получить параметры и user-маппинг фреймбуфера из ядра */
static void gui_fb_init(void) {
    struct gui_fb_i { u32 width, height, pitch, bpp; } info;
    if (syscall(SYS_FB_INFO, (long)&info, 0, 0, 0, 0, 0) != 0) return;
    fb.width  = info.width;
    fb.height = info.height;
    fb.pitch  = info.pitch;
    fb.bpp    = info.bpp;
    long va = syscall(SYS_FB_MAP, 0, 0, 0, 0, 0, 0);
    if (va < 0) return;
    fb.address = (void *)(unsigned long)va;
    using_framebuffer = 1;
}

void gui_main_loop(void) {
    gui_fb_init();

    /* разделяемая память для буфера терминала (gterm пишет, gui рисует) */
    {
        long shm_va = syscall(SYS_SHM_MAP, 0, 0, 0);
        if (shm_va > 0) g_term_shm = (struct term_shm*)shm_va;
        gdlog("gui: startup v4\n");
        if (g_term_shm) {
            g_term_shm->cols = 80;
            g_term_shm->rows = 28;
            g_term_shm->active = 0;
            gdlog("gui: shm OK\n");
        } else {
            gdlog("gui: shm FAILED\n");
        }
    }

    vga_clear();

    vga_putln("Pinex Desktop Environment", ATTR_INFO);
    vga_putln("Initializing GUI...", ATTR_DEFAULT);
    vga_puts("using_framebuffer=", ATTR_DEFAULT);
    vga_put_hex(using_framebuffer, ATTR_DEFAULT);   /* временный дебаг */
    vga_putln("", ATTR_DEFAULT);
    gui_init();

    /* allocate offscreen double buffer (linear RGBA, w*h) */
    if (using_framebuffer) {
        if (gfx_init(&g_gfx, fb.width, fb.height, fb.pitch, fb.bpp, fb.address) < 0) {
            using_framebuffer = 0;
        }
    }

    gui_clear(GUI_BLUE);
    gui_draw_desktop();
    gui_draw_top_bar();
   // gui_draw_status_bar();
    
    /* Встроенный терминал удалён: графический терминал запускается по
       клику на иконку "Term" (gui_launch_terminal -> /bin/gterm). */
    int term2 = gui_create_window("Editor", 100, 50, 55, 30);
    int calc = gui_create_window("Calculator", 170, 80, 40, 25);

    cursor_drawn = false;
    last_mouse_x = -1;
    last_mouse_y = -1;
    
    if (using_framebuffer) {
        mouse.x = fb.width / 2;
        mouse.y = fb.height / 2;
        mouse_set_resolution(fb.width, fb.height);
    } else {
        mouse.x = 100;
        mouse.y = 100;
        mouse_set_resolution(VGA_WIDTH, VGA_HEIGHT);
    }
    
    gui_redraw_all();
    
    mouse_initialized = true;
    last_mouse_left = false;
    
    static u8 last_second = 0xFF;
    rtc_time_t init_time;
    rtc_read(&init_time);
    last_second = init_time.second;

    while (1) {
        {
            static unsigned hb = 0;
            if ((hb++ & 0x3FFF) == 0) gdlog("loop: alive\n");
        }
        if (mouse_has_packet()) {
            mouse_packet_t pkt;
            mouse_get_packet(&pkt);
            
            static int last_mx = -1;
            static int last_my = -1;
            
            if (mouse.left && !last_mouse_left) {
                gui_mouse_click(0);
            } else if (!mouse.left && last_mouse_left) {
                gui_mouse_release(0);
            }
            
            if (mouse.left) {
                if (last_mx >= 0 && last_my >= 0) {
                    int dx = mouse.x - last_mx;
                    int dy = mouse.y - last_my;
                    gui_mouse_drag(dx, dy);
                }
            }
            
            if (mouse.x != last_mx || mouse.y != last_my) {
                gui_draw_mouse();
            }
            
            last_mx = mouse.x;
            last_my = mouse.y;
            last_mouse_left = mouse.left;
        }
        //mouse_poll_usb();

        /* Окно терминала: если запущен acsh (pty) — клавиши идём в него,
           а его вывод читаем из pipe и рисуем; иначе встроенный терминал. */
        if (g_term_win >= 0 && (windows[g_term_win].flags & WIN_VISIBLE)) {
            for (int q = 0; q < 8; q++) {
                char k = (char)syscall(SYS_KEYBOARD, 1, 0, 0, 0, 0, 0);
                if (!k) break;
                if (g_acsh_pid >= 0) gui_pts_send_key(k);
                else term_handle_key(k);
            }
            if (g_acsh_pid >= 0) {
                long wr = syscall(SYS_WAITPID, g_acsh_pid, 0, 0);
                int dr = gui_pts_drain();
                if (wr > 0 || dr < 0) {
                    gdlog("gui: acsh exited (wr/dr)\n");
                    term_puts("\n[acsh exited]\n");
                    gui_pts_teardown();
                }
            }
            if (g_term_redraw_pending) {
                window_t *tw = &windows[g_term_win];
                int px = (int)tw->x * 8, py = (int)tw->y * 16;
                int pw = (int)tw->width * 8, ph = (int)tw->height * 16;
                int pad_x = 8, pad_top = 26, pad_bot = 4;
                int bx = px + pad_x, by = py + pad_top;
                int cols = (pw - pad_x - pad_bot) / 8;
                int rows = (ph - pad_top - pad_bot) / 16;
                if (cols > TERM_COLS) cols = TERM_COLS;
                if (rows > TERM_ROWS) rows = TERM_ROWS;

                int start_row = g_term_r - rows + 1;
                if (start_row < 0) start_row = 0;
                if (start_row + rows > TERM_ROWS) start_row = TERM_ROWS - rows;
                if (start_row < 0) start_row = 0;

                int need_full = g_term_dirty_full ||
                                g_term_view_start_row != start_row ||
                                g_term_view_cols != cols ||
                                g_term_view_rows != rows;

                if (need_full) {
                    gui_draw_terminal(g_term_win);
                    gui_mark_dirty(px, py, pw, ph);
                } else {
                    for (int di = 0; di < rows; di++) {
                        int sr = start_row + di;
                        if (!g_term_dirty_rows[sr]) continue;
                        int c0 = g_term_dirty_c0[sr];
                        int c1 = g_term_dirty_c1[sr];
                        if (c0 < 0) c0 = 0;
                        if (c1 >= cols) c1 = cols - 1;
                        if (c0 > c1) continue;
                        int rx = bx + c0 * 8;
                        int ry = by + di * 16;
                        int rw = (c1 - c0 + 1) * 8;
                        u32 *bb = gfx_backbuffer(&g_gfx);
                        u32 sw = gfx_width(&g_gfx);
                        fb_fill_term_rect_fast(bb, sw, rx, ry, rw, 16, 0x000000);
                        for (int c = c0; c <= c1; c++) {
                            term_cell_t cell = g_term_screen[sr][c];
                            if (cell.ch == ' ' && cell.bg == TERM_DEFAULT_BG && cell.flags == 0) continue;
                            fb_draw_term_cell_fast(bb, sw, bx + c * 8, ry, cell);
                        }
                        gui_mark_dirty(rx, ry, rw, 16);
                    }
                    if (g_term_cursor_visible && g_term_r >= start_row &&
                        g_term_r < start_row + rows && g_term_c >= 0 && g_term_c < cols) {
                        int di = g_term_r - start_row;
                        int cx = bx + g_term_c * 8;
                        int cy = by + di * 16;
                        fb_draw_term_cursor_fast(gfx_backbuffer(&g_gfx), gfx_width(&g_gfx),
                                                 cx, cy, g_term_screen[g_term_r][g_term_c]);
                        gui_mark_dirty(cx, cy, 8, 16);
                    }
                }

                gui_present();
                term_dirty_reset();
                g_term_view_start_row = start_row;
                g_term_view_cols = cols;
                g_term_view_rows = rows;
            }
        }

        /* Вывод acsh рисуется в окне терминала выше (шаг 2: настоящий
           pty в ring-3, без ядра). */

        {
            rtc_time_t t;
            rtc_read(&t);
            if (t.second != last_second) {
                last_second = t.second;
                if (cursor_drawn && last_mouse_x >= 0 && last_mouse_y >= 0) {
                    fb_restore_cursor_bg(last_mouse_x, last_mouse_y);
                    cursor_drawn = false;
                }
                gui_draw_top_bar();
                gui_draw_mouse();
            }
        }
        
        sleep(1);
    }
}

/* ring-3 точка входа (ELF entry = _start) */
void _start(void) {
    gui_main_loop();
    syscall(SYS_EXIT, 0, 0, 0, 0, 0, 0);
}