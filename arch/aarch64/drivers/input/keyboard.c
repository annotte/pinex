// Pineberry - Driver PS/2 keyboard (polling, no 8042 re-programming)
#include "keyboard.h"
#include "../../include/io.h"
#include "types.h"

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

static bool is_letter_sc(u8 sc) {
    if (sc < 58 && sc_map_normal[sc] >= 'a' && sc_map_normal[sc] <= 'z')
        return true;
    return false;
}


kbd_mods_t mods = { false, false, false, false };

void kbd_init(void) {
    while (inb(KBD_STATUS_PORT) & KBD_STATUS_OBF)
        inb(KBD_DATA_PORT);
    mods.shift = false;
    mods.ctrl = false;
    mods.alt = false;
    mods.caps_lock = false;
}

u8 kbd_get_scancode(void) {
    if (!(inb(KBD_STATUS_PORT) & KBD_STATUS_OBF))
        return 0;
    return inb(KBD_DATA_PORT);
}

char kbd_read(void) {
    static int ext_state = 0;
    u8 sc = kbd_get_scancode();
    if (!sc) return 0;

    if (sc == 0xE0) {
        ext_state = 1;
        return 0;
    }

    if (sc == 0xE1) {
        ext_state = 2;
        return 0;
    }

    if (ext_state == 1) {
        ext_state = 0;
        if (sc & 0x80) return 0;
        if (sc == 0x48) return (char)KBD_ARROW_UP;
        if (sc == 0x50) return (char)KBD_ARROW_DOWN;
        if (sc == 0x4B) return (char)KBD_ARROW_LEFT;
        if (sc == 0x4D) return (char)KBD_ARROW_RIGHT;
        return 0;
    }

    if (ext_state == 2) {
        ext_state = 0;
        return 0;
    }


    if (sc & 0x80) {
        u8 rel = sc & 0x7F;
        if (rel == SC_LSHIFT || rel == SC_RSHIFT) mods.shift = false;
        if (rel == SC_LCTRL)  mods.ctrl  = false;
        if (rel == SC_LALT)   mods.alt   = false;
        return 0;
    }


    if (sc == SC_LSHIFT || sc == SC_RSHIFT) { mods.shift = true; return 0; }
    if (sc == SC_LCTRL) { mods.ctrl = true; return 0; }
    if (sc == SC_LALT)  { mods.alt  = true; return 0; }
    if (sc == SC_CAPSLOCK) { mods.caps_lock = !mods.caps_lock; return 0; }
    if (mods.alt && sc >= SC_F1 && sc <= SC_F6) {
        return (char)(KBD_F1 + (sc - SC_F1));
    }


    if (sc >= 58) return 0;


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

    return upper ? sc_map_shift[sc] : sc_map_normal[sc];
}

char kbd_wait(void) {
    char c;
    while (!(c = kbd_read()));
    return c;
}

const kbd_mods_t* kbd_modifiers(void) {
    return &mods;
}

void kbd_handle_irq(void) {
    kbd_get_scancode();
}
