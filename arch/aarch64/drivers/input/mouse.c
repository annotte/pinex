
#include "mouse.h"
#include "keyboard.h"
#include "../video/vga.h"
#include "../../include/io.h"
#include "types.h"

mouse_state_t mouse = {0};

void mouse_init(void) {
    while (inb(KBD_STATUS_PORT) & KBD_STATUS_OBF)
        inb(MOUSE_DATA_PORT);

    outb(KBD_CMD_PORT, 0xA8);
    
    outb(KBD_CMD_PORT, 0x20);
    u8 status = inb(KBD_DATA_PORT) | 0x02;
    outb(KBD_CMD_PORT, 0x60);
    outb(KBD_DATA_PORT, status);
    
    outb(KBD_CMD_PORT, 0xD4);
    outb(MOUSE_DATA_PORT, 0xF6);
    inb(MOUSE_DATA_PORT);
    
    outb(KBD_CMD_PORT, 0xD4);
    outb(MOUSE_DATA_PORT, 0xF4);
    inb(MOUSE_DATA_PORT);
    
    mouse.max_x = using_framebuffer ? fb.width : VGA_WIDTH;
    mouse.max_y = using_framebuffer ? fb.height : VGA_HEIGHT;
    
    mouse.x = mouse.max_x / 2;
    mouse.y = mouse.max_y / 2;
    mouse.x_delta = 0;
    mouse.y_delta = 0;
    mouse.left = false;
    mouse.right = false;
    mouse.middle = false;
    mouse.state = 0;
    mouse.next_byte = 0;
}

void mouse_handle_irq(void) {
    if (!(inb(KBD_STATUS_PORT) & MOUSE_STATUS_OBF)) return;
    if (!(inb(KBD_STATUS_PORT) & MOUSE_STATUS_AUX)) return;
    
    u8 data = inb(MOUSE_DATA_PORT);
    
    if (mouse.next_byte == 0) {
        if ((data & 0x08) != 0x08) return;
        
        mouse.left = (data & 0x01) != 0;
        mouse.right = (data & 0x02) != 0;
        mouse.middle = (data & 0x04) != 0;
        
        mouse.x_sign = (data >> 4) & 1;
        mouse.y_sign = (data >> 5) & 1;
        
        mouse.next_byte = 1;
    }
    else if (mouse.next_byte == 1) {
        mouse.x_delta = (int)(signed char)data;
        mouse.next_byte = 2;
    }
    else if (mouse.next_byte == 2) {
        mouse.y_delta = (int)(signed char)data;
        
        mouse.x += mouse.x_delta;
        mouse.y -= mouse.y_delta;
        
        if (mouse.x < 0) mouse.x = 0;
        if (mouse.x >= (int)mouse.max_x) mouse.x = mouse.max_x - 1;
        if (mouse.y < 0) mouse.y = 0;
        if (mouse.y >= (int)mouse.max_y) mouse.y = mouse.max_y - 1;
        
        mouse.state = 1;
        mouse.next_byte = 0;
    }
}

bool mouse_has_packet(void) {
    return mouse.state == 1;
}

void mouse_get_packet(mouse_packet_t* pkt) {
    if (!pkt) return;
    pkt->x = mouse.x;
    pkt->y = mouse.y;
    pkt->x = mouse.x_delta;
    pkt->y = mouse.y_delta;
    pkt->left = mouse.left;
    pkt->right = mouse.right;
    pkt->middle = mouse.middle;
    pkt->z = 0;
    pkt->wheel_up = false;
    pkt->wheel_down = false;
    pkt->packet_ready = false;
    mouse.state = 0;
}

int mouse_get_x(void) {
    return mouse.x;
}

int mouse_get_y(void) {
    return mouse.y;
}

bool mouse_left_button(void) {
    return mouse.left;
}

bool mouse_right_button(void) {
    return mouse.right;
}

bool mouse_middle_button(void) {
    return mouse.middle;
}