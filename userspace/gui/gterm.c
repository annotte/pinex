/* gterm — графический терминал Pinex (ring-3), запускающий настоящий /bin/acsh
 *
 * Теперь ядро имеет per-process fd table, поэтому gterm может безопасно
 * создать два pty-пайпа и dup2 их на 0/1/2 в дочернем acsh, не задевая
 * консоль GUI.
 *
 * Поток данных:
 *   клавиатура -> gterm -> in_pipe -> acsh (stdin 0)
 *   acsh (stdout 1 / stderr 2) -> out_pipe -> gterm -> shm -> рисует gui
 *
 * Коммуникация с gui — через разделяемую память term_shm, куда gterm
 * пишет символьную сетку терминала.
 */

#include <syscall.h>
#include <string.h>
#include "term_shm.h"
#include "../../include/types.h"

/* локальные номера syscall */
#define S_PIPE      52
#define S_DUP2      61
#define S_FCNTL     54
#define S_FORK      1
#define S_EXEC      9
#define S_EXIT      0
#define S_READ      2
#define S_WRITE     3
#define S_OPEN      4
#define S_CLOSE     5
#define S_KEYB      60
#define S_SLEEP     8
#define S_SHM_MAP   62
#define O_NONBLOCK  0x0004
#define F_SETFL     4

/* лог только в COM1 — /dev/tty0 убивает framebuffer */
static long com_fd = -1;
static void dlog(const char *s) {
    if (com_fd < 0) com_fd = syscall(S_OPEN, (long)"/dev/com1", 0, 0);
    if (com_fd >= 0) syscall(S_WRITE, com_fd, (long)s, strlen(s));
}

static struct term_shm *g_shm;
static int g_cols, g_rows;
static int g_row, g_col;

/* ---------- терминальные примитивы (пишут только в shm) ---------- */

static void term_clear(void) {
    if (!g_shm) return;
    for (int i = 0; i < g_rows * g_cols; i++)
        ((char *)g_shm->screen)[i] = ' ';
    g_row = 0;
    g_col = 0;
    g_shm->cur_r = 0;
    g_shm->cur_c = 0;
}

static void term_scroll(void) {
    for (int r = 0; r < g_rows - 1; r++)
        for (int c = 0; c < g_cols; c++)
            g_shm->screen[r][c] = g_shm->screen[r + 1][c];
    for (int c = 0; c < g_cols; c++)
        g_shm->screen[g_rows - 1][c] = ' ';
    g_row = g_rows - 1;
    g_col = 0;
}

static void term_newline(void) {
    if (g_row >= g_rows - 1)
        term_scroll();
    else {
        g_row++;
        g_col = 0;
    }
}

static void term_putc_raw(char c) {
    if (g_col >= g_cols)
        term_newline();
    if (g_row < g_rows && g_col < g_cols) {
        g_shm->screen[g_row][g_col] = c;
        g_col++;
    }
    if (g_col >= g_cols)
        term_newline();
}

static void term_write(const char *buf, long n) {
    if (!g_shm || n <= 0) return;
    for (long i = 0; i < n; i++) {
        unsigned char c = (unsigned char)buf[i];
        if (c == '\n')
            term_newline();
        else if (c == '\r')
            term_putc_raw('\r');
        else if (c == '\b') {
            /* acsh шлёт "\b \b" — шаг назад, стереть, шаг назад */
            if (g_col > 0) g_col--;
            g_shm->screen[g_row][g_col] = ' ';
        } else
            term_putc_raw((char)c);
    }
    g_shm->cur_r = g_row;
    g_shm->cur_c = g_col;
}

static void term_refresh_cursor(void) {
    g_shm->cur_r = g_row;
    g_shm->cur_c = g_col;
}

/* ---------- точка входа ---------- */

void _start(void) {
    dlog("gterm: _start v6 (pty -> acsh)\n");

    long shm_va = syscall(S_SHM_MAP, 0, 0, 0);
    if (shm_va <= 0) {
        dlog("gterm: shm FAILED\n");
        syscall(S_EXIT, 1, 0, 0);
    }
    g_shm = (struct term_shm *)shm_va;
    dlog("gterm: shm OK\n");

    g_cols = (g_shm->cols > 0 && g_shm->cols <= TERM_SHM_COLS) ? g_shm->cols : 80;
    g_rows = (g_shm->rows > 0 && g_shm->rows <= TERM_SHM_ROWS) ? g_shm->rows : 25;

    term_clear();

    /* ---- pty-пайпы: in = кидать клавиши в acsh, out = читать вывод acsh */
    int in[2], out[2];
    if (syscall(S_PIPE, (long)in, 0, 0) < 0) { dlog("gterm: pipe in FAIL\n"); g_shm->active = 0; syscall(S_EXIT, 1, 0, 0); }
    if (syscall(S_PIPE, (long)out, 0, 0) < 0) { dlog("gterm: pipe out FAIL\n"); g_shm->active = 0; syscall(S_EXIT, 1, 0, 0); }

    long pid = syscall(S_FORK, 0, 0, 0);
    if (pid == 0) {
        /* --- дочерний процесс: подцепить пайпы на 0/1/2 и запустить acsh */
        syscall(S_DUP2, in[0],  0);
        syscall(S_DUP2, out[1], 1);
        syscall(S_DUP2, out[1], 2);
        syscall(S_CLOSE, in[0]);  syscall(S_CLOSE, in[1]);
        syscall(S_CLOSE, out[0]); syscall(S_CLOSE, out[1]);
        dlog("gterm: child exec /bin/acsh\n");
        syscall(S_EXEC, (long)"/bin/acsh", 0, 0);
        dlog("gterm: child exec FAILED\n");
        syscall(S_EXIT, 1, 0, 0);
        for (;;) {}   /* unreachable */
    }
    if (pid < 0) {
        dlog("gterm: fork FAILED\n");
        g_shm->active = 0;
        syscall(S_EXIT, 1, 0, 0);
    }

    /* --- родитель: gterm держит in[1] (пишет клавиши) и out[0] (читает вывод) */
    syscall(S_CLOSE, in[0]);
    syscall(S_CLOSE, out[1]);

    /* неблокирующее чтение вывода acsh */
    syscall(S_FCNTL, out[0], F_SETFL, O_NONBLOCK);

    g_shm->active = 1;
    
    term_refresh_cursor();
    dlog("gterm: pty ready, entering loop\n");

    for (;;) {
        /* 1) съесть весь доступный вывод acsh и нарисовать в shm */
        char drain_buf[256];
        for (;;) {
            long n = syscall(S_READ, out[0], (long)drain_buf, sizeof(drain_buf));
            if (n == -1) {      /* EOF: acsh вышел (закрыл write-end) */
                dlog("gterm: acsh EOF, exit\n");
                term_write("\n[process exited]\n", 18);
                term_refresh_cursor();
                g_shm->active = 0;
                syscall(S_EXIT, 0, 0, 0);
            }
            if (n <= 0) break;  /* O_NONBLOCK: данных пока нет */
            term_write(drain_buf, (long)n);
            term_refresh_cursor();
        }

        /* 2) опросить клавиатуру без блокировки (arg1=1 -> block=false) */
        char c = (char)syscall(S_KEYB, 1, 0, 0, 0, 0, 0);
        if (c) {
            if (c == '\r') c = '\n';    /* Enter */
            syscall(S_WRITE, in[1], (long)&c, 1);
            /* возможно, следующий символ уже готов — продолжаем цикл */
        }

        syscall(S_SLEEP, 2, 0, 0);
    }
}
