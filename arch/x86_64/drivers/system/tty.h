
#ifndef TTY_H
#define TTY_H
#include "types.h"

#define MAX_TTY 6
#define TTY_SCREEN_SIZE (80 * 25 * 2)

void tty_init(void);
void tty_switch(u8 num);
void tty_handle_key(u8 key);
void tty_update_cursor(void);
u8 tty_get_current(void);
void tty_save_screen(void);
void tty_restore_screen(void);

#endif