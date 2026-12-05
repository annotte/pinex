#include "syscall.h"

#define MAX_LINES   512
#define MAX_COLS    240
#define VIEW_COLS   80
#define VIEW_ROWS   25

#define TEXT_TOP    1
#define TEXT_BOT    22                 
#define TEXT_ROWS   (TEXT_BOT - TEXT_TOP + 1)

#define KEY_UP     0x81
#define KEY_DOWN   0x82
#define KEY_LEFT   0x83
#define KEY_RIGHT  0x84

#define CTRL_G     0x07
#define CTRL_O     0x0F
#define CTRL_Q     0x11
#define CTRL_S     0x13
#define CTRL_X     0x18

#define TAB_SPACES 4

static char  lines[MAX_LINES][MAX_COLS];
static int   nlines;
static int   cx, cy;                 
static int   scroll;
static char  path[256];
static int   dirty;
static int   tty_fd;
static char  status[80];

static void write_s(const char *s) {
    unsigned long n = 0;
    while (s[n]) n++;
    write(1, s, n);
}

static void write_n(const char *s, unsigned long n) {
    if (n) write(1, s, n);
}

static unsigned long slen(const char *s) {
    unsigned long n = 0;
    while (s[n]) n++;
    return n;
}

static void scopy(char *d, const char *s, unsigned long max) {
    unsigned long i = 0;
    while (i + 1 < max && s[i]) { d[i] = s[i]; i++; }
    d[i] = 0;
}

static void clear_screen(void) {
    write_s("\033[2J\033[H");
}

static void goto_rc(int r, int c) {
    
    char buf[24];
    int i = 0;
    buf[i++] = '\033';
    buf[i++] = '[';

    if (r < 1) r = 1;
    if (c < 1) c = 1;

    
    if (r >= 100) { buf[i++] = '0' + (r / 100) % 10; }
    if (r >= 10)  { buf[i++] = '0' + (r / 10) % 10; }
    buf[i++] = '0' + (r % 10);

    buf[i++] = ';';

    
    if (c >= 100) { buf[i++] = '0' + (c / 100) % 10; }
    if (c >= 10)  { buf[i++] = '0' + (c / 10) % 10; }
    buf[i++] = '0' + (c % 10);

    buf[i++] = 'H';
    write_n(buf, (unsigned long)i);
}

static void put_spaces(int n) {
    while (n-- > 0) write(1, " ", 1);
}

static int read_key(void) {
    for (;;) {
        char c;
        long n = read(tty_fd, &c, 1);
        if (n <= 0) continue;
        unsigned char u = (unsigned char)c;

        if (u == '\033') {
            char c2;
            if (read(tty_fd, &c2, 1) <= 0) return '\033';
            if (c2 == '[') {
                char c3;
                if (read(tty_fd, &c3, 1) <= 0) continue;
                if (c3 == 'A') return KEY_UP;
                if (c3 == 'B') return KEY_DOWN;
                if (c3 == 'C') return KEY_RIGHT;
                if (c3 == 'D') return KEY_LEFT;
            }
            continue;
        }
        return (int)u;
    }
}

static void set_status(const char *s) {
    scopy(status, s, sizeof(status));
}

static void ensure_one_line(void) {
    if (nlines < 1) {
        lines[0][0] = 0;
        nlines = 1;
        cx = cy = scroll = 0;
    }
}

static void clamp_cursor(void) {
    if (nlines < 1) { ensure_one_line(); return; }
    if (cy < 0) cy = 0;
    if (cy >= nlines) cy = nlines - 1;

    int len = (int)slen(lines[cy]);
    if (cx < 0) cx = 0;
    if (cx > len) cx = len;

    if (cy < scroll) scroll = cy;
    if (cy >= scroll + TEXT_ROWS) scroll = cy - TEXT_ROWS + 1;
    if (scroll < 0) scroll = 0;
}

static void ensure_cursor_visible(void) {
    clamp_cursor();
}

static void insert_newline(void) {
    if (nlines >= MAX_LINES) return;

    int len = (int)slen(lines[cy]);
    if (cx < 0) cx = 0;
    if (cx > len) cx = len;

    int rlen = len - cx;
    char rest[MAX_COLS];
    for (int i = 0; i < rlen && i + 1 < MAX_COLS; i++) rest[i] = lines[cy][cx + i];
    rest[rlen] = 0;

    lines[cy][cx] = 0;

    
    for (int i = nlines; i > cy + 1; i--) {
        scopy(lines[i], lines[i - 1], MAX_COLS);
    }

    scopy(lines[cy + 1], rest, MAX_COLS);
    nlines++;

    cy++;
    cx = 0;
    dirty = 1;
}

static void maybe_autowrap_after_insert(void) {
    
    int len = (int)slen(lines[cy]);
    if (len <= VIEW_COLS) return;
    
    if (cx < 0) cx = 0;
    if (cx > VIEW_COLS) cx = VIEW_COLS;

    insert_newline();
}

static void insert_char_at(char ch) {
    int len = (int)slen(lines[cy]);
    if (len + 1 >= MAX_COLS) return;

    if (cx < 0) cx = 0;
    if (cx > len) cx = len;

    
    for (int i = len; i >= cx; i--) lines[cy][i + 1] = lines[cy][i];
    lines[cy][cx] = ch;
    cx++;
    dirty = 1;

    
    maybe_autowrap_after_insert();
}

static void delete_back(void) {
    if (nlines <= 0) return;
    if (cy < 0) return;

    int len = (int)slen(lines[cy]);

    if (cx > 0) {
        
        for (int i = cx - 1; i < len; i++) lines[cy][i] = lines[cy][i + 1];
        cx--;
        dirty = 1;
        return;
    }

    
    if (cy == 0) return;
    int plen = (int)slen(lines[cy - 1]);
    int clen = (int)slen(lines[cy]);

    if (plen + clen >= MAX_COLS) return; 

    
    for (int i = 0; i < clen; i++) lines[cy - 1][plen + i] = lines[cy][i];
    lines[cy - 1][plen + clen] = 0;

    
    for (int i = cy; i + 1 < nlines; i++) {
        scopy(lines[i], lines[i + 1], MAX_COLS);
    }
    nlines--;
    cy--;
    cx = plen;
    dirty = 1;
}

static void draw(void) {
    clear_screen();

    
    goto_rc(1, 1);
    write_s(" Pinex Edit ");
    if (path[0]) { write_s(" | "); write_s(path); }
    else         { write_s(" | [New File]"); }
    if (dirty) write_s(" *");

    
    for (int r = 0; r < TEXT_ROWS; r++) {
        int li = scroll + r;
        goto_rc(TEXT_TOP + 1 + r, 1);

        if (li < nlines) {
            unsigned long len = slen(lines[li]);
            if (len > VIEW_COLS) len = VIEW_COLS;

            if (len) write_n(lines[li], len);
            if ((int)len < VIEW_COLS) put_spaces(VIEW_COLS - (int)len);
        } else {
            write_s("~");
            put_spaces(VIEW_COLS - 1);
        }
    }

    
    goto_rc(24, 1);
    if (status[0]) write_s(status);
    else write_s("Ctrl+S Save  Ctrl+X Exit  Ctrl+G Help");
    put_spaces(VIEW_COLS - 1);

    
    goto_rc(25, 1);
    write_s("^S Save  ^X Exit  ^G Help  Arrows move  Enter newline  BS delete  Tab spaces");
    put_spaces(VIEW_COLS - 1);

    
    int screen_r = TEXT_TOP + 1 + (cy - scroll);
    int screen_c = cx + 1;
    if (screen_c > VIEW_COLS) screen_c = VIEW_COLS;
    if (screen_r < TEXT_TOP + 1) screen_r = TEXT_TOP + 1;
    if (screen_r > TEXT_BOT + 1) screen_r = TEXT_BOT + 1;

    goto_rc(screen_r, screen_c);
}

static int load_file(const char *p) {
    scopy(path, p, sizeof(path));

    nlines = 1;
    lines[0][0] = 0;
    cx = cy = scroll = 0;
    dirty = 0;

    int fd = open(p, O_RDONLY);
    if (fd < 0) {
        set_status("New file");
        return 0;
    }

    char buf[2048];
    int col = 0;
    lines[0][0] = 0;

    for (;;) {
        long n = read(fd, buf, sizeof(buf));
        if (n <= 0) break;

        for (long i = 0; i < n; i++) {
            unsigned char ch = (unsigned char)buf[i];

            if (ch == '\r') continue;

            if (ch == '\n') {
                lines[cy][col] = 0;

                if (nlines < MAX_LINES) {
                    nlines++;
                    cy++;
                    col = 0;
                    lines[cy][0] = 0;
                } else {
                    set_status("File truncated (too many lines)");
                    close(fd);
                    nlines = MAX_LINES;
                    cy = MAX_LINES - 1;
                    dirty = 0;
                    return 0;
                }
                continue;
            }

            if (ch == '\t') {
                ch = ' '; 
            }

            if (ch >= 32 || ch == ' ') {
                if (col + 1 < MAX_COLS) {
                    lines[cy][col++] = (char)ch;
                    lines[cy][col] = 0;
                }
            }
        }
    }

    close(fd);
    ensure_one_line();

    
    cx = 0; cy = 0; scroll = 0;

    set_status("Loaded");
    dirty = 0;
    return 0;
}

static int save_file(void) {
    if (!path[0]) {
        set_status("No filename — open as: edit <file>");
        return -1;
    }

    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0) {
        set_status("Save failed");
        return -1;
    }

    for (int i = 0; i < nlines; i++) {
        unsigned long len = slen(lines[i]);
        if (len && write(fd, lines[i], len) < 0) {
            close(fd);
            set_status("Write error");
            return -1;
        }
        if (i + 1 < nlines) {
            if (write(fd, "\n", 1) < 0) {
                close(fd);
                set_status("Write error");
                return -1;
            }
        }
    }

    close(fd);
    dirty = 0;
    set_status("Saved");
    return 0;
}

static void show_help(void) {
    set_status("Arrows: move  Enter: newline  BS: delete  Tab: spaces  ^S: save  ^X: exit");
}

static long edit_main(long argc, char **argv) {
    tty_fd = 0;   /* stdin текущего terminal */

    path[0] = 0;
    status[0] = 0;
    dirty = 0;
    cx = cy = scroll = 0;

    nlines = 1;
    lines[0][0] = 0;

    if (argc > 1 && argv[1] && argv[1][0]) {
        load_file(argv[1]);
    } else {
        set_status("edit <file> recommended — Ctrl+S needs a name");
    }

    ensure_one_line();
    clamp_cursor();
    draw();

    for (;;) {
        int k = read_key();

        if (k == CTRL_X || k == CTRL_Q) {
            if (dirty) {
                set_status("Unsaved! ^S save, or ^X again to quit");
                draw();
                int k2 = read_key();
                if (k2 == CTRL_X || k2 == CTRL_Q) break;

                if (k2 == CTRL_S || k2 == CTRL_O) {
                    save_file();
                    draw();
                    continue;
                }

                set_status("Cancelled quit");
                draw();
                continue;
            }
            break;
        }

        if (k == CTRL_S || k == CTRL_O) {
            save_file();
            draw();
            continue;
        }

        if (k == CTRL_G) {
            show_help();
            draw();
            continue;
        }

        if (k == KEY_UP) {
            if (cy > 0) cy--;
            clamp_cursor();
            draw();
            continue;
        }
        if (k == KEY_DOWN) {
            if (cy + 1 < nlines) cy++;
            clamp_cursor();
            draw();
            continue;
        }
        if (k == KEY_LEFT) {
            if (cx > 0) cx--;
            else if (cy > 0) {
                cy--;
                cx = (int)slen(lines[cy]);
            }
            clamp_cursor();
            draw();
            continue;
        }
        if (k == KEY_RIGHT) {
            int len = (int)slen(lines[cy]);
            if (cx < len) cx++;
            else if (cy + 1 < nlines) {
                cy++;
                cx = 0;
            }
            clamp_cursor();
            draw();
            continue;
        }

        if (k == '\n' || k == '\r') {
            insert_newline();
            clamp_cursor();
            draw();
            continue;
        }

        if (k == '\b' || k == 127) {
            delete_back();
            clamp_cursor();
            draw();
            continue;
        }

        if (k == '\t') {
            for (int i = 0; i < TAB_SPACES; i++) insert_char_at(' ');
            clamp_cursor();
            draw();
            continue;
        }

        if (k >= 32 && k < 127) {
            insert_char_at((char)k);
            clamp_cursor();
            draw();
            continue;
        }
    }

    clear_screen();
    return 0;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call edit_main\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}
