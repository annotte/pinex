#ifndef MOUSE_H
#define MOUSE_H

#include "types.h"
#include "input.h"

#define MOUSE_DATA_PORT   0x60
#define MOUSE_STATUS_PORT 0x64
#define MOUSE_CMD_PORT    0x64
#define KBD_CMD_PORT      0x64

#define MOUSE_STATUS_OBF   (1 << 0)
#define MOUSE_STATUS_IBF   (1 << 1)
#define MOUSE_STATUS_AUX   (1 << 5)

#define MOUSE_BUF_SIZE 64

typedef struct {
    int dx, dy;
    int abs_x, abs_y;
    u8 buttons;
} mouse_event_t;

#define MOUSE_BTN_LEFT   (1 << 0)
#define MOUSE_BTN_RIGHT  (1 << 1)
#define MOUSE_BTN_MIDDLE (1 << 2)

typedef struct {
    int x, y;
    int x_delta, y_delta;
    int z;
    bool left, right, middle;
    bool wheel_up, wheel_down;
    bool packet_ready;
} mouse_packet_t;

typedef struct {
    int x, y;
    int x_delta, y_delta;
    int x_acc, y_acc;
    bool left, right, middle;
    bool ack;
    u8 next_byte;
    int state;
    int x_sign, y_sign;
    u32 max_x, max_y;

    bool has_wheel;
    int  wheel_delta;
    u32  resync_count;

    /* событийный кольцевой буфер (модель emexOS) */
    mouse_event_t  evbuf[MOUSE_BUF_SIZE];
    int  ev_head;
    int  ev_tail;

    /* диагностика потока PS/2 (не влияет на логику) */
    u64  ps2_last_tick;
    u64  ps2_last_byte_tick;
    u32  ps2_bytes;
    u32  ps2_pkts;
    u8   ps2_ring[32];
    u8   ps2_ring_idx;
} mouse_state_t;

void mouse_init(void);
void mouse_handle_irq(void);
bool mouse_has_packet(void);
void mouse_get_packet(mouse_packet_t *pkt);
int  mouse_get_x(void);
int  mouse_get_y(void);
bool mouse_left_button(void);
bool mouse_right_button(void);
bool mouse_middle_button(void);
int  mouse_get_wheel(void);
void mouse_set_resolution(u32 width, u32 height);

/* событийный API (emexOS-модель) */
int  mouse_has_event(void);
int  mouse_get_event(mouse_event_t *e);
void mouse_push_event(const mouse_event_t *e);

/* тонкая обёртка: PS/2 → input (src = PS2) */
void input_mouse_report(int dx, int dy, u8 buttons);

/* вызывается из timer_tick */
void mouse_poll_usb(void);

/* опросный фолбэк PS/2: читает байты через ту же машину состояний,
   даже если IRQ12 не стреляет (EC-эмуляция/кворки железа) */
void mouse_poll_ps2(void);

/* отчёт о застрявшем потоке (вызывается раз в секунду из timer_tick) */
void mouse_ps2_stall_report(void);

/* вычерпывает застрявшие байты мыши, накопленные до включения IRQ12
   (F4 включился раньше sti) и сбрасывает синхронизацию пакетов */
void mouse_drain(void);

extern mouse_state_t mouse;

#endif