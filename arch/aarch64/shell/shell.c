
#include "shell.h"
#include "commands.h"
#include "../drivers/video/vga.h"
#include "../drivers/input/keyboard.h"
#include "../drivers/system/timer.h"
#include "../drivers/system/tty.h"
#include "../include/string.h"
#include "../include/io.h"

#define USERNAME  "live"
#define HOSTNAME  "pinex"
#define OS_NAME   "Pinex"
#define OS_VER    "0.0.1"
#define OS_CODE   "Matsu"

static char cwd[256]            = "/home/live";
static char input_buf[SHELL_CMD_MAX];
static int  input_len           = 0;
static int  history_index       = -1;
static u8 prompt_row = 0;
static u8 prompt_col = 0;

static u64 last_blink_tick = 0;
static bool cursor_visible = true;
static bool cursor_enabled = true;
static u8 cursor_row = 0;
static u8 cursor_col = 0;

extern volatile u64 tick_count;
#define BLINK_INTERVAL_TICKS 50

static char*  argv_storage[SHELL_ARGS_MAX];
static char   parse_buf[SHELL_CMD_MAX];

static int parse_args(const char* cmdline, char** argv) {
    kstrncpy(parse_buf, cmdline, SHELL_CMD_MAX - 1);
    parse_buf[SHELL_CMD_MAX - 1] = 0;

    int argc = 0;
    char* p  = parse_buf;

    while (*p && argc < SHELL_ARGS_MAX) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '"') {
            p++;
            argv[argc++] = p;
            while (*p && *p != '"') p++;
            if (*p == '"') *p++ = 0;
        } else {
            argv[argc++] = p;
            while (*p && *p != ' ' && *p != '\t') p++;
            if (*p) *p++ = 0;
        }
    }
    argv[argc] = NULL;
    return argc;
}

typedef enum {
    BOOT_OK = 0,
    BOOT_FAILED = 1,
    BOOT_LOADING = 2
} boot_status_t;

static void print_banner(void) {
    vga_putln("", ATTR_DEFAULT);
    vga_puts("Type ", ATTR_DEFAULT);
    vga_puts("help", ATTR_DEFAULT);
    vga_putln(" for available commands.", ATTR_DEFAULT);
    vga_putln("", ATTR_DEFAULT);
}

void shell_print_prompt(void) {
    vga_puts(USERNAME, ATTR_PROMPT);
    vga_putc('@', ATTR_PROMPT);
    vga_puts(HOSTNAME, ATTR_PROMPT);
    vga_putc(':', ATTR_INPUT);

    if (kstrcmp(cwd, "/home/live") == 0) {
        vga_putc('~', ATTR_PATH);
    } else if (kstrncmp(cwd, "/home/live/", 11) == 0) {
        vga_putc('~', ATTR_PATH);
        vga_puts(cwd + 11, ATTR_PATH);
    } else if (kstrncmp(cwd, "/pine/", 6) == 0) {
        vga_puts(cwd, ATTR_PATH);
    } else if (kstrcmp(cwd, "/pine") == 0) {
        vga_puts(cwd, ATTR_PATH);
    } else {
        vga_puts(cwd, ATTR_PATH);
    }
    vga_puts("$ ", ATTR_INPUT);

    prompt_row = vga_get_row();
    prompt_col = vga_get_col();
}

static void shell_draw_cursor_at(u8 row, u8 col) {
    if (!cursor_enabled) return;
    vga_set_cursor(row, col);
    if (cursor_visible) {
        vga_putc('_', ATTR_INPUT);
    } else {
        vga_putc(' ', ATTR_INPUT);
    }

    vga_set_cursor(row, col);
}

static void shell_hide_cursor(void) {
    if (!cursor_enabled) return;
    cursor_visible = false;
    shell_draw_cursor_at(cursor_row, cursor_col);
}

static void shell_show_cursor(void) {
    if (!cursor_enabled) return;
    cursor_visible = true;
    shell_draw_cursor_at(cursor_row, cursor_col);
}

static void shell_update_cursor(void) {
    if (tick_count - last_blink_tick >= BLINK_INTERVAL_TICKS) {
        last_blink_tick = tick_count;
        cursor_visible = !cursor_visible;
        shell_draw_cursor_at(cursor_row, cursor_col);
    }
}

static void shell_move_cursor_forward(void) {
    cursor_col++;
    vga_set_cursor(cursor_row, cursor_col);
}

static void shell_move_cursor_backward(void) {
    if (cursor_col > prompt_col) {
        cursor_col--;
        vga_set_cursor(cursor_row, cursor_col);
    }
}
static void history_redraw(void) {
    cursor_visible = false;
    vga_set_cursor(prompt_row, 0);
    vga_clear_row(prompt_row, ATTR_INPUT);
    vga_set_cursor(prompt_row, 0);
    vga_puts(USERNAME, ATTR_PROMPT);
    vga_putc('@', ATTR_PROMPT);
    vga_puts(HOSTNAME, ATTR_PROMPT);
    vga_putc(':', ATTR_INPUT);

    if (kstrcmp(cwd, "/home/live") == 0) {
        vga_putc('~', ATTR_PATH);
    } else if (kstrncmp(cwd, "/home/live/", 11) == 0) {
        vga_putc('~', ATTR_PATH);
        vga_puts(cwd + 11, ATTR_PATH);
    } else {
        vga_puts(cwd, ATTR_PATH);
    }
    vga_puts("$ ", ATTR_INPUT);
    vga_puts(input_buf, ATTR_INPUT);
    u8 current_col = (u8)(prompt_col + input_len);
    for (u8 col = current_col; col < 80; col++) {
        vga_set_cursor(prompt_row, col);
        vga_putc(' ', ATTR_INPUT);
    }
    cursor_row = prompt_row;
    cursor_col = current_col;
    vga_set_cursor(cursor_row, cursor_col);

    cursor_visible = true;
    shell_draw_cursor_at(cursor_row, cursor_col);
}

void shell_exec(char* cmdline) {
    const char* trimmed = kskip_spaces(cmdline);
    if (!*trimmed) return;

    int argc = parse_args(trimmed, argv_storage);
    if (argc == 0) return;

    const cmd_entry_t* entry = cmd_lookup(argv_storage[0]);
    if (!entry) {
        vga_puts("  ", ATTR_ERROR);
        vga_puts(argv_storage[0], ATTR_ERROR);
        vga_putln(": command not found. Try 'help'", ATTR_DEFAULT);
        return;
    }

    int accepts_args = 0;
    if (kstrcmp(argv_storage[0], "ls") == 0 ||
        kstrcmp(argv_storage[0], "dir") == 0 ||
        kstrcmp(argv_storage[0], "cd") == 0 ||
        kstrcmp(argv_storage[0], "cat") == 0 ||
        kstrcmp(argv_storage[0], "mkdir") == 0 ||
        kstrcmp(argv_storage[0], "touch") == 0 ||
        kstrcmp(argv_storage[0], "rm") == 0 ||
        kstrcmp(argv_storage[0], "echo") == 0 ||
        kstrcmp(argv_storage[0], "tree") == 0 ||
        kstrcmp(argv_storage[0], "help") == 0 ||
        kstrcmp(argv_storage[0], "?") == 0 ||
        kstrcmp(argv_storage[0], "pipe") == 0 ||
        kstrcmp(argv_storage[0], "ps") == 0 ||
        kstrcmp(argv_storage[0], "nano") == 0) {
        accepts_args = 1;
    }

    if (!accepts_args) {
        for (int i = 1; i < argc; i++) {
            if (argv_storage[i][0] != '-') {
                vga_puts("  ", ATTR_WARN);
                vga_puts(argv_storage[0], ATTR_WARN);
                vga_puts(": unexpected argument '", ATTR_WARN);
                vga_puts(argv_storage[i], ATTR_WARN);
                vga_putln("'. Try '", ATTR_WARN);
                vga_puts(argv_storage[0], ATTR_WARN);
                vga_putln(" --help' for usage", ATTR_WARN);
                return;
            }
        }
    }

    char** argv = argv_storage;
    entry->handler(argc, argv);
}

void shell_set_cwd(const char* path) {
    kstrncpy(cwd, path, sizeof(cwd) - 1);
    cwd[sizeof(cwd) - 1] = 0;
}

const char* shell_get_cwd(void) {
    return cwd;
}

u8 shell_get_cursor_row(void) {
    return cursor_row;
}

u8 shell_get_cursor_col(void) {
    return cursor_col;
}
static void print_boot_line(u32 sec, u32 ms, const char* component, boot_status_t status) {
    vga_putc('[', ATTR_DIM);
    vga_put_u64(sec, ATTR_DIM);
    vga_putc('.', ATTR_DIM);
    if (ms < 10) {
        vga_putc('0', ATTR_DIM);
        vga_putc('0', ATTR_DIM);
        vga_put_u64(ms, ATTR_DIM);
    } else if (ms < 100) {
        vga_putc('0', ATTR_DIM);
        vga_put_u64(ms, ATTR_DIM);
    } else {
        vga_put_u64(ms, ATTR_DIM);
    }
    vga_putc(']', ATTR_DIM);
    vga_putc(' ', ATTR_DEFAULT);
    vga_puts(component, ATTR_DEFAULT);
    vga_putc(' ', ATTR_DEFAULT);
    vga_puts("[", ATTR_DIM);
    if (status == BOOT_OK) {
        vga_puts("OK", ATTR_OK);
    } else if (status == BOOT_FAILED) {
        vga_puts("FAILED", ATTR_ERROR);
    } else {
        vga_puts("..", ATTR_DIM);
    }
    vga_puts("]", ATTR_DIM);
    vga_putc('\n', ATTR_DEFAULT);
}

static void boot_dot(u8 count) {
    for (u8 i = 0; i < count; i++) {
        vga_putc('.', ATTR_DEFAULT);
        timer_sleep_ms(100);
    }
}

static void boot_status(bool success) {
    vga_puts(" [", ATTR_DEFAULT);
    if (success) {
        vga_putln("OK]", ATTR_OK);
    } else {
        vga_putln("FAILED]", ATTR_ERROR);
    }
}

static void boot_step(const char* msg, bool success) {
    vga_puts(msg, ATTR_DEFAULT);
    boot_status(success);
}

static void boot_sequence(void) {
    vga_clear();
    vga_cursor_enable(false);
    timer_init(100);
    vga_putln("Welcome to Pinex!", ATTR_INPUT);
    vga_puts("[ ", ATTR_INPUT);
    vga_puts("OK", ATTR_OK);
    vga_puts(" ] ", ATTR_INPUT);
    vga_putln("Initializing VGA framebuffer", ATTR_DEFAULT);
    
    vga_puts("[ ", ATTR_INPUT);
    vga_puts("OK", ATTR_OK);
    vga_puts(" ] ", ATTR_INPUT);
    vga_putln("Loading keyboard driver", ATTR_DEFAULT);
    kbd_init();
    
    vga_puts("[ ", ATTR_INPUT);
    vga_puts("OK", ATTR_OK);
    vga_puts(" ] ", ATTR_INPUT);
    vga_putln("Loading timer (PIT)", ATTR_DEFAULT);
    
    vga_puts("[ ", ATTR_INPUT);
    vga_puts("OK", ATTR_OK);
    vga_puts(" ] ", ATTR_INPUT);
    vga_putln("Loading memory manager", ATTR_DEFAULT);
    
    vga_puts("[ ", ATTR_INPUT);
    vga_puts("OK", ATTR_OK);
    vga_puts(" ] ", ATTR_INPUT);
    vga_putln("Mounting root filesystem", ATTR_DEFAULT);
    
    vga_puts("[ ", ATTR_INPUT);
    vga_puts("OK", ATTR_OK);
    vga_puts(" ] ", ATTR_INPUT);
    vga_putln("Starting shell (acsh)", ATTR_DEFAULT);

    vga_putc('\n', ATTR_DEFAULT);
}

void shell_init(void) {
    boot_sequence();

    input_len     = 0;
    history_index = -1;
    input_buf[0]  = 0;
    last_blink_tick = 0;
    cursor_visible = true;
    cursor_enabled = true;
    print_banner();
    shell_print_prompt();
    cursor_row = vga_get_row();
    cursor_col = vga_get_col();
    shell_show_cursor();
}

void shell_run(void) {
    while (1) {

        shell_update_cursor();

        char c = kbd_read();
        if (!c) continue;

        tty_handle_key((u8)c);

        if (c == '\n' || c == '\r') {
            input_buf[input_len] = 0;
            if (input_len > 0) {
                cmd_history_push(input_buf);
            }
            history_index = -1;
            shell_hide_cursor();
            vga_putc('\n', ATTR_DEFAULT);
            shell_exec(input_buf);
            input_len    = 0;
            input_buf[0] = 0;
            shell_print_prompt();
            cursor_row = vga_get_row();
            cursor_col = vga_get_col();
            shell_show_cursor();
            continue;
        }

        if (c == '\b') {
            if (input_len > 0) {
                input_len--;
                input_buf[input_len] = 0;

                shell_hide_cursor();
                shell_move_cursor_backward();
                vga_putc(' ', ATTR_INPUT);
                shell_show_cursor();
            }
            continue;
        }

        if ((u8)c == KBD_ARROW_UP) {
            int count = history_count();
            if (count == 0) continue;

            if (history_index == -1) {
                history_index = 0;
            } else if (history_index < count - 1) {
                history_index++;
            } else {
                continue;
            }
            history_get(history_index, input_buf, sizeof(input_buf));
            input_len = (int)kstrlen(input_buf);
            shell_hide_cursor();
            history_redraw();
            shell_show_cursor();
            continue;
        }

        if ((u8)c == KBD_ARROW_DOWN) {
            int count = history_count();
            if (count == 0) continue;
            if (history_index >= 0) {
                history_index--;
                if (history_index >= 0) {
                    history_get(history_index, input_buf, sizeof(input_buf));
                    input_len = (int)kstrlen(input_buf);
                } else {

                    input_buf[0] = 0;
                    input_len = 0;
                }
                shell_hide_cursor();
                history_redraw();
                shell_show_cursor();
            }
            continue;
        }

        if (c >= ' ' && c < 127 && input_len < SHELL_CMD_MAX - 1) {
            if (history_index >= 0) {
                history_index = -1;
                input_buf[0] = 0;
                input_len = 0;
                shell_hide_cursor();
                vga_set_cursor(prompt_row, 0);
                vga_clear_row(prompt_row, ATTR_INPUT);
                vga_set_cursor(prompt_row, 0);
                vga_puts(USERNAME, ATTR_PROMPT);
                vga_putc('@', ATTR_PROMPT);
                vga_puts(HOSTNAME, ATTR_PROMPT);
                vga_putc(':', ATTR_INPUT);
                if (kstrcmp(cwd, "/home/live") == 0) {
                    vga_putc('~', ATTR_PATH);
                } else if (kstrncmp(cwd, "/home/live/", 11) == 0) {
                    vga_putc('~', ATTR_PATH);
                    vga_puts(cwd + 11, ATTR_PATH);
                } else {
                    vga_puts(cwd, ATTR_PATH);
                }
                vga_puts("$ ", ATTR_INPUT);
                prompt_col = vga_get_col();
            }
            shell_hide_cursor();
            input_buf[input_len++] = c;
            vga_putc(c, ATTR_INPUT);
            shell_move_cursor_forward();
            shell_show_cursor();
        }
    }
}