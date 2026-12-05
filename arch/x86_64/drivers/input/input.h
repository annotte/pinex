#ifndef INPUT_H
#define INPUT_H

#include "types.h"

typedef enum {
    INPUT_SRC_PS2 = 0,
    INPUT_SRC_USB = 1,
} input_src_t;

typedef struct {
    int dx, dy;
    int wheel;
    bool left, right, middle;
    input_src_t src;
} input_mouse_report_t;

void input_mouse_push(const input_mouse_report_t *r);
void input_mouse_report_ex(int dx, int dy, int wheel, u8 buttons, input_src_t src);

#endif