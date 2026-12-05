
#ifndef MOUSE_H
#define MOUSE_H

#include "types.h"

#define MOUSE_DATA_PORT   0x60
#define MOUSE_STATUS_PORT 0x64
#define MOUSE_CMD_PORT    0x64
#define KBD_CMD_PORT      0x64

#define MOUSE_STATUS_OBF   (1 << 0)
#define MOUSE_STATUS_IBF   (1 << 1)
#define MOUSE_STATUS_AUX   (1 << 5)

typedef struct {
    int x;
    int y;
    int z;
    bool left;
    bool right;
    bool middle;
    bool wheel_up;
    bool wheel_down;
    bool packet_ready;
} mouse_packet_t;

typedef struct {
    int x;
    int y;
    int x_delta;
    int y_delta;
    int x_acc;
    int y_acc;
    bool left;
    bool right;
    bool middle;
    bool ack;
    u8 next_byte;
    int state;
    int x_sign;
    int y_sign;
    u32 max_x;
    u32 max_y;
} mouse_state_t;

void mouse_init(void);
void mouse_handle_irq(void);
bool mouse_has_packet(void);
void mouse_get_packet(mouse_packet_t* pkt);
int mouse_get_x(void);
int mouse_get_y(void);
bool mouse_left_button(void);
bool mouse_right_button(void);
bool mouse_middle_button(void);

extern mouse_state_t mouse;

#endif