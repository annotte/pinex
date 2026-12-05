#include "mouse.h"
#include "keyboard.h"
#include "input.h"
#include <vga.h>
#include "../../include/io.h"
#include "../../include/types.h"

mouse_state_t mouse = {0};

static void mouse_wait_write(void) {
    int t = 100000;
    while ((inb(KBD_STATUS_PORT) & MOUSE_STATUS_IBF) && --t);
}

static u8 mouse_wait_read(void) {
    int t = 100000;
    while (!(inb(KBD_STATUS_PORT) & MOUSE_STATUS_OBF) && --t);
    return inb(MOUSE_DATA_PORT);
}

static bool mouse_send_cmd(u8 cmd) {
    mouse_wait_write();
    outb(KBD_CMD_PORT, 0xD4);
    mouse_wait_write();
    outb(MOUSE_DATA_PORT, cmd);
    return mouse_wait_read() == 0xFA;
}

static bool mouse_try_enable_wheel(void) {
    if (!mouse_send_cmd(0xF3) || !mouse_send_cmd(200)) return false;
    if (!mouse_send_cmd(0xF3) || !mouse_send_cmd(100)) return false;
    if (!mouse_send_cmd(0xF3) || !mouse_send_cmd(80))  return false;

    mouse_wait_write();
    outb(KBD_CMD_PORT, 0xD4);
    mouse_wait_write();
    outb(MOUSE_DATA_PORT, 0xF2);
    (void)mouse_wait_read();          /* ACK */
    u8 id = mouse_wait_read();
    return (id == 0x03 || id == 0x04);
}

void mouse_init(void) {
    while (inb(KBD_STATUS_PORT) & KBD_STATUS_OBF)
        (void)inb(MOUSE_DATA_PORT);

    outb(KBD_CMD_PORT, 0xA8);         /* enable aux */

    outb(KBD_CMD_PORT, 0x20);
    u8 cfg = mouse_wait_read();
    cfg |= 0x03;                      /* IRQ1 + IRQ12 */
    cfg &= ~0x30;                     /* clocks on */
    outb(KBD_CMD_PORT, 0x60);
    mouse_wait_write();
    outb(MOUSE_DATA_PORT, cfg);

    if (!mouse_send_cmd(0xF6))
        vga_putln("[MOUSE] Reset failed", ATTR_WARN);

    mouse.has_wheel = mouse_try_enable_wheel();

    if (!mouse_send_cmd(0xF4))
        vga_putln("[MOUSE] Enable reporting failed", ATTR_WARN);

    mouse.max_x = using_framebuffer ? fb.width  : VGA_WIDTH;
    mouse.max_y = using_framebuffer ? fb.height : VGA_HEIGHT;
    mouse.x = (int)mouse.max_x / 2;
    mouse.y = (int)mouse.max_y / 2;
    mouse.x_delta = mouse.y_delta = mouse.wheel_delta = 0;
    mouse.left = mouse.right = mouse.middle = false;
    mouse.state = 0;
    mouse.next_byte = 0;
    mouse.resync_count = 0;
    mouse.ps2_bytes = 0;
    mouse.ps2_pkts = 0;
    mouse.ps2_last_tick = 0;

    vga_putln(mouse.has_wheel
              ? "[MOUSE] PS/2 IntelliMouse ready"
              : "[MOUSE] PS/2 mouse ready", ATTR_DEFAULT);
}

void mouse_set_resolution(u32 w, u32 h) {
    mouse.max_x = w;
    mouse.max_y = h;
    if (mouse.x >= (int)w) mouse.x = (int)w - 1;
    if (mouse.y >= (int)h) mouse.y = (int)h - 1;
}

extern volatile u64 tick_count;

void mouse_handle_irq(void) {
    u8 status = inb(KBD_STATUS_PORT);
    if (!(status & MOUSE_STATUS_OBF)) return;
    if (!(status & MOUSE_STATUS_AUX)) return;

    u8 data = inb(MOUSE_DATA_PORT);
    int pkt = mouse.has_wheel ? 4 : 3;

    mouse.ps2_bytes++;
    mouse.ps2_last_byte_tick = tick_count;
    mouse.ps2_ring[mouse.ps2_ring_idx & 31] = data;
    mouse.ps2_ring_idx++;

    if (mouse.next_byte == 0) {
        if ((data & 0x08) != 0x08 || (data & 0xC0)) {
            mouse.resync_count++;
            return;
        }
        mouse.left   = !!(data & 0x01);
        mouse.right  = !!(data & 0x02);
        mouse.middle = !!(data & 0x04);
        mouse.x_sign = (data >> 4) & 1;
        mouse.y_sign = (data >> 5) & 1;
        mouse.next_byte = 1;
    } else if (mouse.next_byte == 1) {
        /* 9-битный знак: бит4 из байта0 дополняет смещение до -256 */
        mouse.x_delta = mouse.x_sign ? (int)data - 256 : (int)data;
        mouse.next_byte = 2;
    } else if (mouse.next_byte == 2) {
        /* 9-битный знак по биту5 байта0 */
        mouse.y_delta = mouse.y_sign ? (int)data - 256 : (int)data;
        if (pkt == 4) {
            mouse.next_byte = 3;
            return;
        }
        input_mouse_report_ex(mouse.x_delta, mouse.y_delta, 0,
            (mouse.left ? 1 : 0) | (mouse.right ? 2 : 0) | (mouse.middle ? 4 : 0),
            INPUT_SRC_PS2);
        mouse.next_byte = 0;
        mouse.ps2_pkts++;
        mouse.ps2_last_tick = tick_count;
    } else if (mouse.next_byte == 3) {
        signed char z = (signed char)(data & 0x0F);
        if (z & 0x08) z = (signed char)(z | 0xF0);
        mouse.wheel_delta = z;
        input_mouse_report_ex(mouse.x_delta, mouse.y_delta, mouse.wheel_delta,
            (mouse.left ? 1 : 0) | (mouse.right ? 2 : 0) | (mouse.middle ? 4 : 0),
            INPUT_SRC_PS2);
        mouse.next_byte = 0;
        mouse.ps2_pkts++;
        mouse.ps2_last_tick = tick_count;
    }
}

bool mouse_has_packet(void) { return mouse.state == 1; }

void mouse_get_packet(mouse_packet_t *pkt) {
    if (!pkt) return;
    pkt->x = mouse.x;
    pkt->y = mouse.y;
    pkt->x_delta = mouse.x_delta;
    pkt->y_delta = mouse.y_delta;
    pkt->z = mouse.wheel_delta;
    pkt->left = mouse.left;
    pkt->right = mouse.right;
    pkt->middle = mouse.middle;
    pkt->wheel_up = mouse.wheel_delta > 0;
    pkt->wheel_down = mouse.wheel_delta < 0;
    pkt->packet_ready = false;
    mouse.state = 0;
    mouse.wheel_delta = 0;
}

int  mouse_get_x(void)        { return mouse.x; }
int  mouse_get_y(void)        { return mouse.y; }
int  mouse_get_wheel(void)    { return mouse.wheel_delta; }
bool mouse_left_button(void)  { return mouse.left; }
bool mouse_right_button(void) { return mouse.right; }
bool mouse_middle_button(void){ return mouse.middle; }

/* PS/2-совместимая обёртка (без wheel) */
void input_mouse_report(int dx, int dy, u8 buttons) {
    input_mouse_report_ex(dx, dy, 0, buttons, INPUT_SRC_PS2);
}

/* ==== событийный кольцевой буфер (модель emexOS) ==== */
int mouse_has_event(void) {
    return (mouse.ev_head != mouse.ev_tail) ? 1 : 0;
}

int mouse_get_event(mouse_event_t *e) {
    if (mouse.ev_head == mouse.ev_tail) return -1;
    if (!e) { mouse.ev_head = (mouse.ev_head + 1) % MOUSE_BUF_SIZE; return 0; }
    *e = mouse.evbuf[mouse.ev_head];
    mouse.ev_head = (mouse.ev_head + 1) % MOUSE_BUF_SIZE;
    return 0;
}

void mouse_push_event(const mouse_event_t *e) {
    if (!e) return;
    int next = (mouse.ev_tail + 1) % MOUSE_BUF_SIZE;
    if (next == mouse.ev_head) return;   /* переполнение: теряем новые */
    mouse.evbuf[mouse.ev_tail] = *e;
    mouse.ev_tail = next;
}

/* опросный фолбэк PS/2: та же машина состояний, что и по IRQ12.
   Дубликат-чтение безопасно: OBF мьютексит байт, IRQ без байта — no-op. */
static void ps2_com_puts(const char *s) {
    while (*s) {
        int t = 100000;
        while (!(inb(0x3F8 + 5) & 0x20) && --t);
        if (t > 0) outb(0x3F8, *s);
        s++;
    }
}

static void ps2_com_num(u64 v) {
    char b[24]; int p = 0;
    do { b[p++] = (char)('0' + (v % 10)); v /= 10; } while (v);
    while (p) {
        int t = 100000;
        while (!(inb(0x3F8 + 5) & 0x20) && --t);
        if (t > 0) outb(0x3F8, b[--p]);
    }
}

void mouse_poll_ps2(void) {
    /* watchdog: незавершённая последовательность слишком долго без данных — сброс */
    if (mouse.next_byte != 0 && tick_count - mouse.ps2_last_byte_tick > 5000) {
        ps2_com_puts("[MOUSE] RESYNC nxt=");
        ps2_com_num(mouse.next_byte);
        ps2_com_puts(" resync=");
        ps2_com_num(mouse.resync_count);
        ps2_com_puts(" b=");
        ps2_com_num(mouse.ps2_bytes);
        ps2_com_puts(" p=");
        ps2_com_num(mouse.ps2_pkts);
        ps2_com_puts("\r\n");
        mouse.next_byte = 0;
        mouse.x_sign = 0;
        mouse.y_sign = 0;
    }
    /* вычерпываем весь FIFO мыши в один тик, НЕ трогая байты клавиатуры */
    for (;;) {
        u8 st = inb(KBD_STATUS_PORT);
        if (!(st & MOUSE_STATUS_OBF)) break;
        if (!(st & MOUSE_STATUS_AUX)) break;   /* сканкод клавиатуры - не наш */
        mouse_handle_irq();
    }
}

/* раз в секунду из timer_tick: отчёт только при застревании потока */
void mouse_ps2_stall_report(void) {
    static u64 last_report = 0;
    if (tick_count - last_report < 1000) return;
    last_report = tick_count;
    if (mouse.ps2_pkts == 0) return;                     /* ещё не было потока */
    if (tick_count - mouse.ps2_last_byte_tick < 500) return; /* поток жив */

    /* Отладочный лог отключен, чтобы не засорять вывод.
    ps2_com_puts("[MOUSE] STALL b=");
    ps2_com_num(mouse.ps2_bytes);
    ps2_com_puts(" p=");
    ps2_com_num(mouse.ps2_pkts);
    ps2_com_puts(" nxt=");
    ps2_com_num(mouse.next_byte);
    ps2_com_puts(" obf=");
    ps2_com_num(inb(KBD_STATUS_PORT) & MOUSE_STATUS_OBF ? 1 : 0);
    ps2_com_puts(" lt=");
    ps2_com_num(mouse.ps2_last_byte_tick);
    ps2_com_puts(" t=");
    ps2_com_num(tick_count);
    ps2_com_puts(" ring=");
    for (int i = 0; i < 16; i++) {
        u8 b = mouse.ps2_ring[(mouse.ps2_ring_idx + i) & 31];
        ps2_com_puts(" ");
        ps2_com_num(b >> 4);
        ps2_com_num(b & 15);
    }
    ps2_com_puts("\r\n");
    */
}

void mouse_drain(void) {
    while (inb(KBD_STATUS_PORT) & MOUSE_STATUS_OBF)
        (void)inb(MOUSE_DATA_PORT);
    mouse.next_byte = 0;
    mouse.x_sign = 0;
    mouse.y_sign = 0;
    mouse.resync_count = 0;
    mouse.ps2_bytes = 0;
    mouse.ps2_pkts = 0;
    mouse.ps2_ring_idx = 0;
}

/* объявлена в mouse.h, реализуется в usb_mouse.c */