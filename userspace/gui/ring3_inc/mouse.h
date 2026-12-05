#ifndef RING3_MOUSE_H
#define RING3_MOUSE_H
#include "../../include/types.h"
#include <syscall.h>

typedef struct {
    int x, y;
    int left, right, middle;
    int max_x, max_y;
    int x_delta, y_delta, wheel_delta;
    int state;
} mouse_state_t;

typedef struct {
    int x, y;
    int x_delta, y_delta, z;
    int left, right, middle;
    int wheel_up, wheel_down;
    int packet_ready;
} mouse_packet_t;

/* единственный экземпляр в TU (gui.c) */
static mouse_state_t mouse = {0};

/* снимок, который отдаёт ядро через SYS_MOUSE */
struct gui_mouse_snap { int x, y, left, right, middle; };

static inline int mouse_has_packet(void) {
    struct gui_mouse_snap s;
    if (syscall(SYS_MOUSE, (long)&s, 0, 0, 0, 0, 0) < 0) return 0;
    mouse.x = s.x; mouse.y = s.y;
    mouse.left   = s.left   ? 1 : 0;
    mouse.right  = s.right  ? 1 : 0;
    mouse.middle = s.middle ? 1 : 0;
    return 1;
}

static inline void mouse_get_packet(mouse_packet_t *pkt) {
    if (!pkt) return;
    pkt->x = mouse.x; pkt->y = mouse.y;
    pkt->x_delta = mouse.x_delta; pkt->y_delta = mouse.y_delta;
    pkt->z = mouse.wheel_delta;
    pkt->left = mouse.left; pkt->right = mouse.right; pkt->middle = mouse.middle;
    pkt->wheel_up = mouse.wheel_delta > 0;
    pkt->wheel_down = mouse.wheel_delta < 0;
    pkt->packet_ready = 0;
    mouse.state = 0;
    mouse.wheel_delta = 0;
}

static inline void mouse_set_resolution(u32 w, u32 h) {
    mouse.max_x = (int)w; mouse.max_y = (int)h;
}

#endif
