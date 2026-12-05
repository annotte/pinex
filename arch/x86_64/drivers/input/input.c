#include "input.h"
#include "mouse.h"
#include "../../include/io.h"

void input_mouse_push(const input_mouse_report_t *r) {
    if (!r) return;

    mouse.x_delta = r->dx;
    mouse.y_delta = r->dy;
    mouse.wheel_delta = r->wheel;

    mouse.x += r->dx;
    mouse.y -= r->dy;

    if (mouse.max_x > 0) {
        if (mouse.x < 0) mouse.x = 0;
        if (mouse.x >= (int)mouse.max_x) mouse.x = (int)mouse.max_x - 1;
    } else if (mouse.x < 0) {
        mouse.x = 0;   /* границ ещё нет - хотя бы не давать уйти в минус */
    }

    if (mouse.max_y > 0) {
        if (mouse.y < 0) mouse.y = 0;
        if (mouse.y >= (int)mouse.max_y) mouse.y = (int)mouse.max_y - 1;
    } else if (mouse.y < 0) {
        mouse.y = 0;
    }

    mouse.left   = r->left;
    mouse.right  = r->right;
    mouse.middle = r->middle;
    mouse.state  = 1;

    /* копия в событийный буфер (емexOS-модель) для GUI-потребителей */
    mouse_event_t ev;
    ev.dx      = r->dx;
    ev.dy      = r->dy;
    ev.abs_x   = mouse.x;
    ev.abs_y   = mouse.y;
    ev.buttons = (r->left ? MOUSE_BTN_LEFT : 0) |
                 (r->right ? MOUSE_BTN_RIGHT : 0) |
                 (r->middle ? MOUSE_BTN_MIDDLE : 0);
    mouse_push_event(&ev);
}

void input_mouse_report_ex(int dx, int dy, int wheel, u8 buttons, input_src_t src) {
    input_mouse_report_t r = {
        .dx     = dx,
        .dy     = dy,
        .wheel  = wheel,
        .left   = !!(buttons & 0x01),
        .right  = !!(buttons & 0x02),
        .middle = !!(buttons & 0x04),
        .src    = src,
    };
    input_mouse_push(&r);
}