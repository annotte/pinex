
#ifndef GUI_H
#define GUI_H
#include "../../include/types.h"
#include <mouse.h>

#define GUI_WHITE         15
#define GUI_BLACK          0
#define GUI_GRAY           7
#define GUI_DKGRAY         8
#define GUI_BLUE           1
#define GUI_RED            4
#define GUI_GREEN          2
#define GUI_CYAN           3
#define GUI_YELLOW         6

#define WIN_VISIBLE        0x01
#define WIN_ACTIVE         0x02
#define WIN_DRAGGING       0x04
#define WIN_RESIZING       0x08
#define WIN_BORDER         0x10

#define WIN_BORDER_SINGLE  0
#define WIN_BORDER_DOUBLE  1
#define WIN_BORDER_ROUNDED 2

#define TITLE_LEFT         0
#define TITLE_CENTER       1
#define TITLE_RIGHT        2

typedef struct {
    char title[64];
    u32 x, y;
    u32 width, height;
    u8 bg_color;
    u8 fg_color;
    u8 border_color;
    u8 title_color;
    u8 flags;
    u8 border_style;
    u8 title_align;
    int id;
} window_t;

#define MAX_WINDOWS 16

void gui_init(void);
void gui_set_mode(int mode);

void gui_clear(u8 color);
void gui_clear_area(u32 x, u32 y, u32 w, u32 h, u8 color);
void gui_draw_rect(u32 x, u32 y, u32 w, u32 h, u8 color);
void gui_draw_rect_filled(u32 x, u32 y, u32 w, u32 h, u8 color);
void gui_draw_border(u32 x, u32 y, u32 w, u32 h, u8 color, int style);
void gui_draw_line_h(u32 x, u32 y, u32 w, u8 color);
void gui_draw_line_v(u32 x, u32 y, u32 h, u8 color);

void gui_draw_char(char c, u32 x, u32 y, u8 attr);
void gui_draw_text(const char* text, u32 x, u32 y, u8 attr);
void gui_draw_text_centered(const char* text, u32 x, u32 y, u32 w, u8 attr);

int gui_create_window(const char* title, u32 x, u32 y, u32 w, u32 h);
void gui_draw_window(int id);
void gui_redraw_all(void);
void gui_set_active_window(int id);
void gui_close_window(int id);
void gui_move_window(int id, u32 new_x, u32 new_y);
void gui_resize_window(int id, u32 new_w, u32 new_h);
int gui_get_active_window(void);
int gui_find_window(int x, int y);

void gui_draw_mouse(void);
void gui_move_mouse(int x, int y);
void gui_mouse_click(int button);
mouse_state_t* gui_get_mouse(void);

void gui_main_loop(void);
void gui_draw_desktop(void);
void gui_draw_status_bar(void);
void gui_draw_top_bar(void);
void gui_redraw_all_no_clear(void);

#endif
