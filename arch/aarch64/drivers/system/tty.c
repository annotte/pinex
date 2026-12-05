
#include "tty.h"
#include "../video/vga.h"
#include "../input/keyboard.h"
#include "timer.h"
#include "../../include/string.h"
#include "../../shell/shell.h"

#define MAX_TTY 6
#define TTY_TEXT_SIZE (80 * 25)

typedef struct {
    char text[TTY_TEXT_SIZE];
    u8 attr[TTY_TEXT_SIZE];
    u8 cursor_row;
    u8 cursor_col;
    bool active;
} tty_state_t;

static tty_state_t ttys[MAX_TTY];
static u8 current_tty = 0;

void tty_init(void) {
    for (int i = 0; i < MAX_TTY; i++) {
        kmemset(ttys[i].text, ' ', TTY_TEXT_SIZE);
        kmemset(ttys[i].attr, ATTR_DEFAULT, TTY_TEXT_SIZE);
        ttys[i].cursor_row = 0;
        ttys[i].cursor_col = 0;
        ttys[i].active = 0;
    }
    current_tty = 0;
    ttys[0].active = 1;
}

void tty_save_screen(void) {
    ttys[current_tty].cursor_row = shell_get_cursor_row();
    ttys[current_tty].cursor_col = shell_get_cursor_col();
    
    extern char vga_text[80 * 25];
    extern u8 vga_attr[80 * 25];
    kmemcpy(ttys[current_tty].text, vga_text, TTY_TEXT_SIZE);
    kmemcpy(ttys[current_tty].attr, vga_attr, TTY_TEXT_SIZE);
}

static void redraw_screen(void) {
    extern char vga_text[80 * 25];
    extern u8 vga_attr[80 * 25];
    kmemcpy(vga_text, ttys[current_tty].text, TTY_TEXT_SIZE);
    kmemcpy(vga_attr, ttys[current_tty].attr, TTY_TEXT_SIZE);
    
    for (int i = 0; i < TTY_TEXT_SIZE; i++) {
        int x = i % 80;
        int y = i / 80;
        vga_set_cursor((u8)y, (u8)x);
        vga_putc(ttys[current_tty].text[i], ttys[current_tty].attr[i]);
    }
}

void tty_restore_screen(void) {
    redraw_screen();
    vga_set_cursor(ttys[current_tty].cursor_row, ttys[current_tty].cursor_col);
}

void tty_switch(u8 num) {
    if (num >= MAX_TTY) return;
    if (num == current_tty) return;
    
    tty_save_screen();
    current_tty = num;
    ttys[current_tty].active = 1;
    vga_clear();
    tty_restore_screen();
}

void tty_handle_key(u8 key) {
    if (key >= KBD_F1 && key <= KBD_F6) {
        extern kbd_mods_t mods;
        mods.alt = false;
        u8 tty_num = key - KBD_F1;
        if (tty_num < MAX_TTY) {
            tty_switch(tty_num);
        }
    }
}

void tty_update_cursor(void) {
    vga_set_cursor(vga_get_row(), vga_get_col());
}

u8 tty_get_current(void) {
    return current_tty;
}