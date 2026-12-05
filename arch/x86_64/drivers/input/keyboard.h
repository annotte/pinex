
#ifndef KEYBOARD_H
#define KEYBOARD_H

#include "types.h"

#define KBD_DATA_PORT    0x60
#define KBD_STATUS_PORT  0x64

#define KBD_STATUS_OBF   (1 << 0)
#define KBD_STATUS_IBF   (1 << 1)
#define KBD_STATUS_AUX   (1 << 5)

#define SC_ESCAPE     0x01
#define SC_BACKSPACE  0x0E
#define SC_TAB        0x0F
#define SC_ENTER      0x1C
#define SC_LSHIFT     0x2A
#define SC_RSHIFT     0x36
#define SC_LCTRL      0x1D
#define SC_RCTRL      0x1D
#define SC_LALT       0x38
#define SC_RALT       0x38
#define SC_CAPSLOCK   0x3A
#define SC_F1         0x3B
#define SC_F2         0x3C
#define SC_F3         0x3D
#define SC_F4         0x3E
#define SC_F5         0x3F
#define SC_F6         0x40
#define SC_F7         0x41
#define SC_F8         0x42
#define SC_F9         0x43
#define SC_F10        0x44
#define SC_F11        0x57
#define SC_F12        0x58
#define SC_UP         0x48
#define SC_DOWN       0x50
#define SC_LEFT       0x4B
#define SC_RIGHT      0x4D
#define SC_DELETE     0x53
#define SC_HOME       0x47
#define SC_END        0x4F
#define SC_PAGEUP     0x49
#define SC_PAGEDOWN   0x51
#define SC_INSERT     0x52

#define CTRL_A        0x01
#define CTRL_B        0x02
#define CTRL_C        0x03
#define CTRL_D        0x04
#define CTRL_E        0x05
#define CTRL_F        0x06
#define CTRL_G        0x07
#define CTRL_H        0x08
#define CTRL_I        0x09
#define CTRL_J        0x0A
#define CTRL_K        0x0B
#define CTRL_L        0x0C
#define CTRL_M        0x0D
#define CTRL_N        0x0E
#define CTRL_O        0x0F
#define CTRL_P        0x10
#define CTRL_Q        0x11
#define CTRL_R        0x12
#define CTRL_S        0x13
#define CTRL_T        0x14
#define CTRL_U        0x15
#define CTRL_V        0x16
#define CTRL_W        0x17
#define CTRL_X        0x18
#define CTRL_Y        0x19
#define CTRL_Z        0x1A

#define KBD_ARROW_UP    0x81
#define KBD_ARROW_DOWN  0x82
#define KBD_ARROW_LEFT  0x83
#define KBD_ARROW_RIGHT 0x84
#define KBD_HOME         0x85
#define KBD_END          0x86
#define KBD_DELETE       0x87
#define KBD_INSERT       0x88
#define KBD_PAGEUP       0x89
#define KBD_PAGEDOWN     0x8A

#define KBD_F1          0xF1
#define KBD_F2          0xF2
#define KBD_F3          0xF3
#define KBD_F4          0xF4
#define KBD_F5          0xF5
#define KBD_F6          0xF6

typedef struct {
    bool shift;
    bool ctrl;
    bool alt;
    bool caps_lock;
} kbd_mods_t;

extern kbd_mods_t mods;

void kbd_init(void);
char kbd_read(void);
char kbd_read_ex(bool enqueue, bool block);
u8 kbd_get_scancode(void);
void kbd_poll(void);
const kbd_mods_t* kbd_modifiers(void);
char kbd_wait(void);
void kbd_handle_irq(void);
char kbd_read_nonblock(void);
bool kbd_has_key(void);
#endif
