
#include "../drivers/video/vga.h"
#include "../drivers/input/keyboard.h"
#include "shell.h"
#include "../include/string.h"
#include "../fs/vfs.h"

#define NANO_MAX_LINES 256
#define NANO_MAX_LINE_LEN 256

#define NANO_HEADER_ROW  0

static char lines[NANO_MAX_LINES][NANO_MAX_LINE_LEN];
static int line_count = 0;
static int cursor_x = 0;
static int cursor_y = 0;
static int scroll_y = 0;
static char current_file[256] = "";
static int modified = 0;
static int running = 1;

static int help1_row(void) {
    return (int)vga_rows() - 2;
}

static int help2_row(void) {
    return (int)vga_rows() - 1;
}

static int status_row(void) {
    return (int)vga_rows() - 3;
}

static int text_rows(void) {
    return (int)vga_rows() - 4;
}

static void nano_clear_row(int row, u8 attr) {
    vga_clear_row((u8)row, attr);
}

static void nano_render_header(void) {
    u32 cols = vga_cols();
    nano_clear_row(NANO_HEADER_ROW, ATTR_STATUS);

    vga_set_cursor(NANO_HEADER_ROW, 1);
    vga_puts(" Pinex Nano ", ATTR_STATUS_BOLD);

    vga_set_cursor(NANO_HEADER_ROW, 18);
    vga_putc(' ', ATTR_STATUS);
    vga_putc('|', ATTR_STATUS);
    vga_putc(' ', ATTR_STATUS);

    int mid = 22;
    if (current_file[0] != 0) {
        int flen = (int)kstrlen(current_file);
        int start = mid;
        if (start + flen > (int)cols - 2) {
            start = (int)cols - 2 - flen;
            if (start < mid) start = mid;
        }
        vga_set_cursor(NANO_HEADER_ROW, (u8)start);
        vga_puts(current_file, ATTR_STATUS_BOLD);
    } else {
        vga_set_cursor(NANO_HEADER_ROW, (u8)mid);
        vga_puts("[New File]", ATTR_DIM);
    }

    if (modified) {
        char mod_str[8] = " * ";
        int mod_x = (int)cols - 4;
        if (mod_x > (int)mid) {
            vga_set_cursor(NANO_HEADER_ROW, (u8)mod_x);
            vga_puts(mod_str, ATTR_WARN);
        }
    }
}

static void nano_render_help(void) {
    int h1 = help1_row();
    int h2 = help2_row();
    u32 cols = vga_cols();
    nano_clear_row(h1, ATTR_HELP);
    nano_clear_row(h2, ATTR_HELP);

    int left = (int)cols / 8;
    int right = (int)cols * 5 / 8;

    vga_set_cursor((u8)h1, (u8)left);
    vga_puts("^O Save", ATTR_HELP);
    vga_set_cursor((u8)h1, (u8)right);
    vga_puts("^X Exit", ATTR_HELP);

    vga_set_cursor((u8)h2, (u8)left);
    vga_puts("^G Help", ATTR_HELP);
    vga_set_cursor((u8)h2, (u8)right);
    vga_puts("Arrows", ATTR_HELP);
}

static void nano_render_status(const char *msg, u8 attr) {
    int sr = status_row();
    nano_clear_row(sr, ATTR_STATUS);
    if (msg && msg[0]) {
        vga_set_cursor((u8)sr, 2);
        vga_puts(msg, attr);
    }
}

static void nano_render_lines(void) {
    int rows = text_rows();

    for (int r = 0; r < rows; r++) {
        int line_idx = scroll_y + r;
        int display_row = NANO_HEADER_ROW + 1 + r;
        vga_clear_row((u8)display_row, ATTR_DEFAULT);
        if (line_idx < line_count) {
            vga_set_cursor((u8)display_row, 0);
            vga_puts(lines[line_idx], ATTR_DEFAULT);
        }
    }
}

static void nano_render(void) {
    nano_render_header();
    nano_render_lines();
    nano_render_help();
    nano_render_status(NULL, ATTR_STATUS);

    u32 cols = vga_cols();
    if (cursor_y >= scroll_y && cursor_y < scroll_y + text_rows()) {
        u8 cursor_row = (u8)(NANO_HEADER_ROW + 1 + (cursor_y - scroll_y));
        u8 cursor_col = (u8)cursor_x;
        if (cursor_col >= cols) cursor_col = (u8)(cols - 1);
        vga_set_cursor(cursor_row, cursor_col);
        vga_putc('_', ATTR_INPUT);
    }
}

static void nano_ensure_visible(void) {
    int rows = text_rows();
    if (cursor_y < scroll_y) {
        scroll_y = cursor_y;
        nano_render();
    } else if (cursor_y >= scroll_y + rows) {
        scroll_y = cursor_y - rows + 1;
        nano_render();
    }
}

static void nano_enter(void);

static void nano_refresh_line(int line_idx) {
    int display_row = NANO_HEADER_ROW + 1 + (line_idx - scroll_y);
    vga_clear_row((u8)display_row, ATTR_DEFAULT);
    vga_set_cursor((u8)display_row, 0);
    vga_puts(lines[line_idx], ATTR_DEFAULT);
}

static void nano_refresh_cursor(int old_x, int old_y) {
    u32 cols = vga_cols();

    if (old_y >= scroll_y && old_y < scroll_y + text_rows()) {
        u8 row = (u8)(NANO_HEADER_ROW + 1 + (old_y - scroll_y));
        u8 col = (u8)old_x;
        if (col >= cols) col = (u8)(cols - 1);
        vga_set_cursor(row, col);
        if (old_x < (int)kstrlen(lines[old_y])) {
            vga_putc(lines[old_y][old_x], ATTR_DEFAULT);
        } else {
            vga_putc(' ', ATTR_DEFAULT);
        }
    }

    if (cursor_y >= scroll_y && cursor_y < scroll_y + text_rows()) {
        u8 row = (u8)(NANO_HEADER_ROW + 1 + (cursor_y - scroll_y));
        u8 col = (u8)cursor_x;
        if (col >= cols) col = (u8)(cols - 1);
        vga_set_cursor(row, col);
        vga_putc('_', ATTR_INPUT);
    }
}

static void nano_init(void) {
    for (int i = 0; i < NANO_MAX_LINES; i++) {
        lines[i][0] = 0;
    }
    line_count = 1;
    cursor_x = 0;
    cursor_y = 0;
    scroll_y = 0;
    current_file[0] = 0;
    modified = 0;
}

static void nano_open_file(const char* filename) {
    char full_path[256];
    if (filename[0] == '/') {
        kstrcpy(full_path, filename);
    } else {
        kstrcpy(full_path, shell_get_cwd());
        if (kstrlen(full_path) > 1 && full_path[kstrlen(full_path) - 1] != '/') {
            kstrcat(full_path, "/");
        }
        kstrcat(full_path, filename);
    }

    int fd = vfs_open(full_path, 0);
    if (fd < 0) {
        nano_init();
        kstrcpy(current_file, full_path);
        nano_render();
        return;
    }

    for (int i = 0; i < NANO_MAX_LINES; i++) {
        lines[i][0] = 0;
    }
    line_count = 0;

    char line_buf[NANO_MAX_LINE_LEN];
    int pos = 0;
    char c;

    while (vfs_read(fd, &c, 1) > 0) {
        if (c == '\n' || pos >= NANO_MAX_LINE_LEN - 1) {
            line_buf[pos] = 0;
            if (line_count < NANO_MAX_LINES) {
                kstrcpy(lines[line_count], line_buf);
                line_count++;
            }
            pos = 0;
        } else {
            line_buf[pos++] = c;
        }
    }

    if (pos > 0 && line_count < NANO_MAX_LINES) {
        line_buf[pos] = 0;
        kstrcpy(lines[line_count], line_buf);
        line_count++;
    }

    vfs_close(fd);
    if (line_count == 0) line_count = 1;

    kstrcpy(current_file, full_path);
    cursor_x = 0;
    cursor_y = 0;
    scroll_y = 0;
    modified = 0;
    nano_render();
}

static void nano_save_file(void) {
    if (current_file[0] == 0) {
        int sr = status_row();
        nano_clear_row(sr, ATTR_STATUS);
        vga_set_cursor((u8)sr, 2);
        vga_puts("Save as: ", ATTR_STATUS_BOLD);
        vga_cursor_enable(true);

        char filename[NANO_MAX_LINE_LEN] = "";
        int fname_len = 0;

        while (1) {
            char c = kbd_read();
            if (!c) continue;

            if (c == '\n' || c == '\r') break;
            if (c == CTRL_C) { filename[0] = 0; break; }
            if (c == '\b') {
                if (fname_len > 0) {
                    fname_len--;
                    filename[fname_len] = 0;
                    vga_set_cursor((u8)sr, 11);
                    for (int i = 0; i < (int)kstrlen(filename) + 1; i++) {
                        vga_putc(' ', ATTR_STATUS);
                    }
                    vga_set_cursor((u8)sr, 11);
                    vga_puts(filename, ATTR_STATUS);
                }
                continue;
            }
            if (c >= 32 && c < 127 && fname_len < NANO_MAX_LINE_LEN - 1) {
                filename[fname_len++] = c;
                filename[fname_len] = 0;
                vga_putc(c, ATTR_STATUS);
            }
        }
        vga_cursor_enable(false);

        if (filename[0] != 0) {
            if (filename[0] != '/') {
                char full_path[256];
                kstrcpy(full_path, shell_get_cwd());
                if (kstrlen(full_path) > 1 && full_path[kstrlen(full_path) - 1] != '/') {
                    kstrcat(full_path, "/");
                }
                kstrcat(full_path, filename);
                kstrcpy(current_file, full_path);
            } else {
                kstrcpy(current_file, filename);
            }
        } else {
            nano_render();
            return;
        }
    }

    vfs_touch(current_file);
    int fd = vfs_open(current_file, 0);
    if (fd < 0) {
        nano_render_status("Cannot open file!", ATTR_ERROR);
        return;
    }

    if (vfs_truncate(fd) < 0) {
        vfs_close(fd);
        nano_render_status("Truncate failed!", ATTR_ERROR);
        return;
    }

    int write_ok = 1;
    for (int i = 0; i < line_count; i++) {
        if (vfs_write(fd, lines[i], kstrlen(lines[i])) < 0) { write_ok = 0; break; }
        if (vfs_write(fd, "\n", 1) < 0) { write_ok = 0; break; }
    }

    vfs_close(fd);
    if (write_ok) {
        modified = 0;
        nano_render_status("Saved!", ATTR_OK);
    } else {
        nano_render_status("Error writing file!", ATTR_ERROR);
    }
    nano_render_header();
}

static void nano_help(void) {
    vga_clear();
    u32 rows = vga_rows();

    vga_set_cursor(1, 2);
    vga_puts("Nano Editor - Help", ATTR_HEADER);
    vga_set_cursor(2, 2);
    for (u32 i = 0; i < 20; i++) vga_putc('=', ATTR_DIM);

    int y = 4;
    vga_set_cursor((u8)y, 2);
    vga_puts("Commands:", ATTR_HEADER);
    y += 2;
    vga_set_cursor((u8)y, 4);
    vga_puts("Ctrl+O    Save file", ATTR_DEFAULT);
    y++;
    vga_set_cursor((u8)y, 4);
    vga_puts("Ctrl+X    Exit", ATTR_DEFAULT);
    y++;
    vga_set_cursor((u8)y, 4);
    vga_puts("Ctrl+G    Show this help", ATTR_DEFAULT);
    y++;
    vga_set_cursor((u8)y, 4);
    vga_puts("Arrows    Navigate", ATTR_DEFAULT);

    vga_set_cursor((u8)(rows - 2), 2);
    vga_puts("Press any key...", ATTR_DIM);
    while (kbd_read() == 0);
    nano_render();
}

static void nano_input(char c) {
    u32 cols = vga_cols();

    if (cursor_x >= (int)cols) {
        nano_enter();
    }

    if (cursor_y >= line_count) {
        while (line_count <= cursor_y && line_count < NANO_MAX_LINES) {
            lines[line_count][0] = 0;
            line_count++;
        }
    }

    int len = (int)kstrlen(lines[cursor_y]);
    if (cursor_x >= len) {
        if (len + 1 < NANO_MAX_LINE_LEN) {
            lines[cursor_y][len] = c;
            lines[cursor_y][len + 1] = 0;
        }
    } else {
        if (len + 1 < NANO_MAX_LINE_LEN) {
            for (int i = len; i > cursor_x; i--) {
                lines[cursor_y][i] = lines[cursor_y][i - 1];
            }
            lines[cursor_y][cursor_x] = c;
        }
    }

    int old_x = cursor_x;
    int old_y = cursor_y;
    cursor_x++;

    if (cursor_y >= scroll_y && cursor_y < scroll_y + text_rows()) {
        nano_refresh_line(cursor_y);
    }

    nano_refresh_cursor(old_x, old_y);
    nano_ensure_visible();
    modified = 1;
}

static void nano_backspace(void) {
    if (cursor_x > 0) {
        int len = (int)kstrlen(lines[cursor_y]);
        for (int i = cursor_x - 1; i < len - 1; i++) {
            lines[cursor_y][i] = lines[cursor_y][i + 1];
        }
        lines[cursor_y][len - 1] = 0;

        int old_x = cursor_x;
        int old_y = cursor_y;
        cursor_x--;

        if (cursor_y >= scroll_y && cursor_y < scroll_y + text_rows()) {
            nano_refresh_line(cursor_y);
        }

        nano_refresh_cursor(old_x, old_y);
        modified = 1;
    } else if (cursor_y > 0) {
        int prev_len = (int)kstrlen(lines[cursor_y - 1]);
        int curr_len = (int)kstrlen(lines[cursor_y]);

        if (prev_len + curr_len < NANO_MAX_LINE_LEN) {
            kstrcpy(lines[cursor_y - 1] + prev_len, lines[cursor_y]);
            for (int i = cursor_y; i < line_count - 1; i++) {
                kstrcpy(lines[i], lines[i + 1]);
            }
            lines[line_count - 1][0] = 0;
            line_count--;
            cursor_y--;
            cursor_x = prev_len;
            modified = 1;
            nano_render();
        }
    }
}

static void nano_delete(void) {
    int len = (int)kstrlen(lines[cursor_y]);
    if (cursor_x < len) {
        for (int i = cursor_x; i < len - 1; i++) {
            lines[cursor_y][i] = lines[cursor_y][i + 1];
        }
        lines[cursor_y][len - 1] = 0;
        modified = 1;
        nano_render();
    } else if (cursor_y < line_count - 1) {
        int curr_len = (int)kstrlen(lines[cursor_y]);
        int next_len = (int)kstrlen(lines[cursor_y + 1]);
        if (curr_len + next_len < NANO_MAX_LINE_LEN) {
            kstrcpy(lines[cursor_y] + curr_len, lines[cursor_y + 1]);
            for (int i = cursor_y + 1; i < line_count - 1; i++) {
                kstrcpy(lines[i], lines[i + 1]);
            }
            lines[line_count - 1][0] = 0;
            line_count--;
            modified = 1;
            nano_render();
        }
    }
}

static void nano_enter(void) {
    if (line_count >= NANO_MAX_LINES) return;

    for (int i = line_count; i > cursor_y + 1; i--) {
        kstrcpy(lines[i], lines[i - 1]);
    }

    kstrcpy(lines[cursor_y + 1], lines[cursor_y] + cursor_x);
    lines[cursor_y][cursor_x] = 0;
    line_count++;

    cursor_y++;
    cursor_x = 0;

    modified = 1;
    nano_render();
}

static void nano_cursor_left(void) {
    if (cursor_x > 0) {
        int old_x = cursor_x;
        int old_y = cursor_y;
        cursor_x--;
        nano_refresh_cursor(old_x, old_y);
    } else if (cursor_y > 0) {
        int old_x = cursor_x;
        int old_y = cursor_y;
        cursor_y--;
        cursor_x = (int)kstrlen(lines[cursor_y]);
        nano_ensure_visible();
        nano_refresh_cursor(old_x, old_y);
    }
}

static void nano_cursor_right(void) {
    int len = (int)kstrlen(lines[cursor_y]);
    if (cursor_x < len) {
        int old_x = cursor_x;
        int old_y = cursor_y;
        cursor_x++;
        nano_refresh_cursor(old_x, old_y);
    } else if (cursor_y < line_count - 1) {
        int old_x = cursor_x;
        int old_y = cursor_y;
        cursor_y++;
        cursor_x = 0;
        nano_ensure_visible();
        nano_refresh_cursor(old_x, old_y);
    }
}

static void nano_cursor_up(void) {
    if (cursor_y > 0) {
        int old_x = cursor_x;
        int old_y = cursor_y;
        cursor_y--;
        nano_ensure_visible();
        nano_refresh_cursor(old_x, old_y);
    }
}

static void nano_cursor_down(void) {
    if (cursor_y < line_count - 1) {
        int old_x = cursor_x;
        int old_y = cursor_y;
        cursor_y++;
        nano_ensure_visible();
        nano_refresh_cursor(old_x, old_y);
    }
}

static void nano_exit_confirm(void) {
    if (modified) {
        nano_clear_row(help1_row(), ATTR_HELP);
        vga_set_cursor((u8)help1_row(), 2);
        vga_puts("Save changes? (y/n)", ATTR_WARN);
        while (1) {
            char key = kbd_read();
            if (!key) continue;
            if (key == CTRL_C) break;
            if (key == 'y' || key == 'Y') { nano_save_file(); running = 0; break; }
            if (key == 'n' || key == 'N') { running = 0; break; }
        }
    } else {
        running = 0;
    }
}

void cmd_nano(int argc, char** argv) {
    nano_init();
    running = 1;
    vga_clear();
    vga_cursor_enable(false);

    if (argc >= 2 && argv[1][0] != 0) {
        nano_open_file(argv[1]);
    } else {
        nano_render();
    }

    while (running) {
        char c = kbd_read();
        if (!c) continue;

        if (mods.ctrl) {
            switch (c) {
                case CTRL_O: nano_save_file(); break;
                case CTRL_X: nano_exit_confirm(); break;
                case CTRL_G: nano_help(); break;
                case CTRL_H: nano_backspace(); break;
                case CTRL_C: break;
            }
            continue;
        }

        switch (c) {
            case '\n':
            case '\r':
                nano_enter();
                break;
            case '\b':
                nano_backspace();
                break;
            case 127:
                nano_delete();
                break;
            case KBD_ARROW_UP:
                nano_cursor_up();
                break;
            case KBD_ARROW_DOWN:
                nano_cursor_down();
                break;
            case KBD_ARROW_LEFT:
                nano_cursor_left();
                break;
            case KBD_ARROW_RIGHT:
                nano_cursor_right();
                break;
            default:
                if (c >= 32 && c < 127) {
                    nano_input(c);
                }
                break;
        }
    }

    vga_clear();
    shell_print_prompt();
}
