// arch/x86_64/drivers/input/keyboard.c
#include "keyboard.h"
#include "../../include/io.h"
#include <types.h>
#include <vga.h>

extern void process_signal_foreground(int sig);
extern int process_get_foreground(void);

#define SIGINT 2
#define SIGTSTP 20

#define KBD_BUFFER_SIZE 256
#define KBD_RAW_SIZE    64

static char kbd_buffer[KBD_BUFFER_SIZE];
static int kbd_buffer_head = 0;
static int kbd_buffer_tail = 0;

static u8 kbd_raw[KBD_RAW_SIZE];
static int kbd_raw_head = 0;
static int kbd_raw_tail = 0;

static const char sc_map_normal[58] = {
    0,
    '\x1B',
    '1', '2', '3', '4', '5', '6', '7', '8', '9', '0',
    '-', '=',
    '\b',
    '\t',
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p',
    '[', ']',
    '\n',
    0,
    'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l',
    ';', '\'', '`',
    0,
    '\\',
    'z', 'x', 'c', 'v', 'b', 'n', 'm',
    ',', '.', '/',
    0,
    '*',
    0,
    ' ',
};

static const char sc_map_shift[58] = {
    0,
    '\x1B',
    '!', '@', '#', '$', '%', '^', '&', '*', '(', ')',
    '_', '+',
    '\b',
    '\t',
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P',
    '{', '}',
    '\n',
    0,
    'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L',
    ':', '"', '~',
    0,
    '|',
    'Z', 'X', 'C', 'V', 'B', 'N', 'M',
    '<', '>', '?',
    0,
    '*',
    0,
    ' ',
};

kbd_mods_t mods = { false, false, false, false };

static bool is_letter_sc(u8 sc) {
    if (sc < 58 && sc_map_normal[sc] >= 'a' && sc_map_normal[sc] <= 'z')
        return true;
    return false;
}

static void kbd_enqueue_char(char c) {
    if (c == 0) return;
    int next = (kbd_buffer_head + 1) % KBD_BUFFER_SIZE;
    if (next != kbd_buffer_tail) {
        kbd_buffer[kbd_buffer_head] = c;
        kbd_buffer_head = next;
    }
}

u8 kbd_get_scancode(void) {
    u8 st = inb(KBD_STATUS_PORT);
    if (!(st & KBD_STATUS_OBF))
        return 0;
    if (st & KBD_STATUS_AUX)
        return 0;   /* это байт мыши: не воруем, пусть её драйвер его прочитает */
    return inb(KBD_DATA_PORT);
}

/* Забирает все клавиатурные байты из FIFO 0x64 в кольцо.
   Вызывается из timer_tick ДО полла мыши: пока клавиша торчит в буфере
   (AUX=0), за ней застревает вся очередь мыши. Кольцо кормит kbd_read. */
void kbd_poll(void) {
    static bool poll_ctrl = false;

    for (;;) {
        u8 st = inb(KBD_STATUS_PORT);
        if (!(st & KBD_STATUS_OBF))
            break;
        if (st & KBD_STATUS_AUX)
            break;
        u8 sc = inb(KBD_DATA_PORT);

        if (sc == SC_LCTRL || sc == SC_RCTRL) { poll_ctrl = true; }
        if (sc == 0x9D) { poll_ctrl = false; }

        if (poll_ctrl && sc == 0x2E) {
            if (process_get_foreground() > 0)
                process_signal_foreground(SIGINT);
            else
                kbd_enqueue_char(CTRL_C);
            continue;
        }

        if (poll_ctrl && sc == 0x2C) { /* Ctrl+Z */
            if (process_get_foreground() > 0)
                process_signal_foreground(SIGTSTP);
            else
                kbd_enqueue_char(CTRL_Z);
            continue;
        }

        int next = (kbd_raw_head + 1) % KBD_RAW_SIZE;
        if (next != kbd_raw_tail) {
            kbd_raw[kbd_raw_head] = sc;
            kbd_raw_head = next;
        }
    }
}

static u8 kbd_next_scancode(void) {
    if (kbd_raw_head != kbd_raw_tail) {
        u8 sc = kbd_raw[kbd_raw_tail];
        kbd_raw_tail = (kbd_raw_tail + 1) % KBD_RAW_SIZE;
        return sc;
    }
    return kbd_get_scancode();
}

void kbd_init(void) {
    kbd_buffer_head = 0;
    kbd_buffer_tail = 0;
    kbd_raw_head = 0;
    kbd_raw_tail = 0;
    
    while (inb(KBD_STATUS_PORT) & KBD_STATUS_OBF)
        inb(KBD_DATA_PORT);
    
    mods.shift = false;
    mods.ctrl = false;
    mods.alt = false;
    mods.caps_lock = false;
    
    vga_putln("[KBD] Keyboard initialized (polling mode)", ATTR_DEFAULT);
}

char kbd_read_ex(bool enqueue, bool block) {
    static int ext_state = 0;

    if (kbd_buffer_head != kbd_buffer_tail) {
        char c = kbd_buffer[kbd_buffer_tail];
        kbd_buffer_tail = (kbd_buffer_tail + 1) % KBD_BUFFER_SIZE;
        return c;
    }

    while (1) {
        if (kbd_buffer_head != kbd_buffer_tail) {
            char c = kbd_buffer[kbd_buffer_tail];
            kbd_buffer_tail = (kbd_buffer_tail + 1) % KBD_BUFFER_SIZE;
            return c;
        }

        u8 sc = kbd_next_scancode();
        if (!sc) {
            if (!block) return 0;
            // Обновляем курсор перед ожиданием
            vga_cursor_update();
            __asm__ volatile("hlt");
            continue;
        }

        if (sc == 0xE0) {
            ext_state = 1;
            continue;
        }

        if (sc == 0xE1) {
            ext_state = 2;
            continue;
        }

        if (ext_state == 1) {
            ext_state = 0;
            if (sc & 0x80) continue;
            if (sc == SC_UP)        return KBD_ARROW_UP;
            if (sc == SC_DOWN)      return KBD_ARROW_DOWN;
            if (sc == SC_LEFT)      return KBD_ARROW_LEFT;
            if (sc == SC_RIGHT)     return KBD_ARROW_RIGHT;
            if (sc == SC_HOME)      return KBD_HOME;
            if (sc == SC_END)       return KBD_END;
            if (sc == SC_DELETE)    return KBD_DELETE;
            if (sc == SC_INSERT)    return KBD_INSERT;
            if (sc == SC_PAGEUP)    return KBD_PAGEUP;
            if (sc == SC_PAGEDOWN)  return KBD_PAGEDOWN;
            continue;
        }

        if (ext_state == 2) {
            ext_state = 0;
            continue;
        }

        if (sc & 0x80) {
            u8 rel = sc & 0x7F;
            if (rel == SC_LSHIFT || rel == SC_RSHIFT) mods.shift = false;
            if (rel == SC_LCTRL || rel == SC_RCTRL)   mods.ctrl  = false;
            if (rel == SC_LALT  || rel == SC_RALT)    mods.alt   = false;
            continue;
        }

        if (sc == SC_LSHIFT || sc == SC_RSHIFT) { mods.shift = true; continue; }
        if (sc == SC_LCTRL  || sc == SC_RCTRL)  { mods.ctrl = true; continue; }
        if (sc == SC_LALT   || sc == SC_RALT)   { mods.alt  = true; continue; }
        if (sc == SC_CAPSLOCK) { mods.caps_lock = !mods.caps_lock; continue; }

        if (sc >= 58) continue;

        if (mods.ctrl) {
            char base = sc_map_normal[sc];
            if (base >= 'a' && base <= 'z') {
                return (char)(base - 'a' + 1);
            }
            if (base >= 'A' && base <= 'Z') {
                return (char)(base - 'A' + 1);
            }
        }

        bool upper = mods.shift;
        if (mods.caps_lock && is_letter_sc(sc)) upper = !upper;

        char result = upper ? sc_map_shift[sc] : sc_map_normal[sc];
        
        return result;
    }
}

char kbd_read(void) {
    return kbd_read_ex(true, true);
}

char kbd_read_nonblock(void) {
    if (kbd_buffer_head == kbd_buffer_tail) {
        // Проверяем свежие данные
        u8 sc = kbd_get_scancode();
        if (sc) {
            // Если есть scancode, но буфер пуст
            return 0;
        }
        return 0;
    }
    char c = kbd_buffer[kbd_buffer_tail];
    kbd_buffer_tail = (kbd_buffer_tail + 1) % KBD_BUFFER_SIZE;
    return c;
}

bool kbd_has_key(void) {
    if (kbd_buffer_head != kbd_buffer_tail) {
        return true;
    }
    
    if (inb(KBD_STATUS_PORT) & KBD_STATUS_OBF) {
        char c = kbd_read_nonblock();
        if (c) {
            return true;
        }
    }
    
    return false;
}

const kbd_mods_t* kbd_modifiers(void) {
    return &mods;
}

void kbd_handle_irq(void) {
    kbd_poll();
}



char kbd_wait(void) {
    char c;
    while (!(c = kbd_read()));
    return c;
}