#include "syscall.h"

#ifndef NULL
#define NULL ((void*)0)
#endif

#define CMD_MAX       256
#define ARGS_MAX      16
#define MAX_CMDS      8
#define MAX_JOBS      8
#define MAX_JOB_PIDS  8
#define TASK_MAX      16
#define HIST_MAX      32
#define HIST_LEN      128
#define KBD_ARROW_UP   0x81
#define KBD_ARROW_DOWN 0x82
#define MAX_PIPE_FDS  ((MAX_CMDS - 1) * 2)

#define PROC_ZOMBIE   4
#define PROC_STOPPED  6
#define SIGINT        2
#define SIGTSTP       20
#define SIGCONT       18

static char history[HIST_MAX][HIST_LEN];
static int hist_count = 0;
static int hist_pos = 0;
static char hist_saved[CMD_MAX];
static char buf[CMD_MAX];
static int pos = 0;

static void repl_prompt(void);
static char path_env[256] = "/usr/bin:/bin";

typedef struct {
    char *argv[ARGS_MAX];
    int argc;
    char *infile;
    char *outfile;
    int append;
} shell_cmd_t;

typedef struct {
    int used;
    int id;
    int npids;
    int pids[MAX_JOB_PIDS];
    int done[MAX_JOB_PIDS];
    int stopped;
    char text[CMD_MAX];
} shell_job_t;

static shell_job_t jobs[MAX_JOBS];
static int next_job_id = 1;

static void write_s(const char *s) {
    unsigned long n = 0;
    while (s[n]) n++;
    syscall(SYS_WRITE, 1, (long)s, n);
}

static void write_err(const char *s) {
    unsigned long n = 0;
    while (s[n]) n++;
    syscall(SYS_WRITE, 2, (long)s, n);
}

static void write_c(char c) { syscall(SYS_WRITE, 1, (long)&c, 1); }

static void write_digit(long v) {
    char tmp[24];
    int i = 0;
    unsigned long x;
    if (v < 0) { write_c('-'); x = (unsigned long)(-v); }
    else x = (unsigned long)v;
    if (x == 0) tmp[i++] = '0';
    while (x > 0) { tmp[i++] = (char)('0' + (x % 10)); x /= 10; }
    while (i > 0) write_c(tmp[--i]);
}

static int str_eq(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return *a == *b;
}

static int starts_with(const char *s, const char *p) {
    while (*p) { if (*s++ != *p++) return 0; }
    return 1;
}

static void str_copy(char *dst, const char *src, int max) {
    int i = 0;
    if (max <= 0) return;
    while (src && src[i] && i < max - 1) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}

static void redraw_input_line(void) {
    /* VGA console and serial terminals both understand this ANSI sequence. */
    write_s("\033[2K\r");
    repl_prompt();
    for (int i = 0; i < pos; i++) write_c(buf[i]);
}

static void set_input_line(const char *s) {
    int i = 0;
    if (!s) s = "";
    while (s[i] && i < CMD_MAX - 1) { buf[i] = s[i]; i++; }
    buf[i] = 0;
    pos = i;
    redraw_input_line();
}

static void hist_apply(int idx) {
    const char *h = (idx >= 0 && idx < hist_count) ? history[idx] : "";
    set_input_line(h);
}

static void hist_move_up(void) {
    if (hist_count <= 0 || hist_pos >= hist_count) return;
    if (hist_pos == 0) str_copy(hist_saved, buf, sizeof(hist_saved));
    hist_pos++;
    /* history[0] is the newest entry; each step moves toward older entries. */
    hist_apply(hist_pos - 1);
}

static void hist_move_down(void) {
    if (hist_pos <= 0) return;
    hist_pos--;
    if (hist_pos == 0) set_input_line(hist_saved);
    else hist_apply(hist_pos - 1);
}

/* Positive means Up, negative means Down, zero means an ordinary key. */
static int history_key_direction(unsigned char key) {
    if (key == KBD_ARROW_UP) return 1;
    if (key == KBD_ARROW_DOWN) return -1;
    return 0;
}

static void hist_push(const char *s) {
    if (!s || !*s) return;
    if (hist_count < HIST_MAX) hist_count++;
    for (int i = hist_count - 1; i > 0; i--)
        for (int j = 0; j < HIST_LEN; j++) history[i][j] = history[i-1][j];
    int i = 0;
    while (i < HIST_LEN - 1 && s[i]) { history[0][i] = s[i]; i++; }
    history[0][i] = 0;
    hist_pos = 0;
}

#define HISTORY_FILE "/home/live/.history"
static void hist_file_append(const char *s) {
    int fd = syscall(SYS_OPEN, (long)HISTORY_FILE, O_WRONLY | O_CREAT, 0);
    if (fd < 0) return;
    syscall(SYS_LSEEK, fd, 0, SEEK_END);
    unsigned long n = 0;
    while (s[n]) n++;
    syscall(SYS_WRITE, fd, (long)s, n);
    char nl = '\n';
    syscall(SYS_WRITE, fd, (long)&nl, 1);
    syscall(SYS_CLOSE, fd, 0, 0);
}

static void hist_file_load(void) {
    int fd = syscall(SYS_OPEN, (long)HISTORY_FILE, O_RDONLY, 0);
    if (fd < 0) return;
    char line[HIST_LEN];
    int n = 0;
    for (;;) {
        char c;
        long r = syscall(SYS_READ, fd, (long)&c, 1);
        if (r <= 0) break;
        if (c == '\n') {
            if (n > 0) { line[n] = 0; hist_push(line); }
            n = 0;
        } else if (n < HIST_LEN - 1) line[n++] = c;
    }
    if (n > 0) { line[n] = 0; hist_push(line); }
    syscall(SYS_CLOSE, fd, 0, 0);
}

static int path_lookup(const char *cmd, char *out, unsigned long outsz) {
    if (!cmd || !cmd[0]) return -1;
    if (cmd[0] == '/') { str_copy(out, cmd, (int)outsz); return 0; }
    unsigned long len = 0;
    while (path_env[len]) len++;
    unsigned long start = 0;
    for (unsigned long i = 0; i <= len; i++) {
        if (i == len || path_env[i] == ':') {
            unsigned long dlen = i - start, o = 0;
            for (unsigned long k = 0; k < dlen && o < outsz - 1; k++) out[o++] = path_env[start + k];
            if (o > 0 && out[o - 1] != '/' && o < outsz - 1) out[o++] = '/';
            for (unsigned long k = 0; cmd[k] && o < outsz - 1; k++) out[o++] = cmd[k];
            out[o] = 0;
            struct stat st;
            if (syscall(SYS_STAT, (long)out, (long)&st, 0) == 0) return 0;
            start = i + 1;
        }
    }
    return -1;
}

static void repl_prompt(void) {
    char name[32];
    if (syscall(SYS_USERNAME, (long)name, sizeof(name), 0) == 0) write_s(name);
    else write_s("live");
    write_s("@pinex:~$ ");
}

/* parse_word above needs the start pointer before compaction; this wrapper keeps it. */
static char *read_word(const char *src, int *ip, char *store, int *sp, int cap) {
    int start = *sp;
    int i = *ip;
    char quote = 0;
    while (src[i]) {
        char c = src[i];
        if (quote) {
            if (c == quote) { quote = 0; i++; continue; }
            if (c == '\\' && src[i + 1]) c = src[++i];
            if (*sp >= cap - 1) return NULL;
            store[(*sp)++] = c; i++; continue;
        }
        if (c == '\'' || c == '"') { quote = c; i++; continue; }
        if (c == '\\' && src[i + 1]) {
            if (*sp >= cap - 1) return NULL;
            store[(*sp)++] = src[i + 1]; i += 2; continue;
        }
        if (c == ' ' || c == '\t' || c == '\n' || c == '|' || c == '<' || c == '>' || c == '&') break;
        if (*sp >= cap - 1) return NULL;
        store[(*sp)++] = c; i++;
    }
    if (quote || *sp == start) return NULL;
    store[(*sp)++] = 0;
    *ip = i;
    return &store[start];
}

static int parse_line(const char *src, shell_cmd_t *cmds, int *ncmd, int *bg,
                      char *store, int store_cap) {
    int i = 0, sp = 0, cur = 0;
    *ncmd = 1; *bg = 0;
    for (int c = 0; c < MAX_CMDS; c++) {
        cmds[c].argc = 0; cmds[c].infile = NULL; cmds[c].outfile = NULL; cmds[c].append = 0;
        for (int a = 0; a < ARGS_MAX; a++) cmds[c].argv[a] = NULL;
    }
    while (src[i]) {
        while (src[i] == ' ' || src[i] == '\t' || src[i] == '\n') i++;
        if (!src[i]) break;
        if (src[i] == '|') {
            if (cmds[cur].argc == 0 || cur + 1 >= MAX_CMDS) return -1;
            cur++; *ncmd = cur + 1; i++; continue;
        }
        if (src[i] == '&') {
            int j = i + 1; while (src[j] == ' ' || src[j] == '\t') j++;
            if (src[j] != 0) return -1;
            *bg = 1; i = j; break;
        }
        if (src[i] == '<' || src[i] == '>') {
            char op = src[i++];
            int append = 0;
            if (op == '>' && src[i] == '>') { append = 1; i++; }
            while (src[i] == ' ' || src[i] == '\t') i++;
            if (!src[i]) return -1;
            char *w = read_word(src, &i, store, &sp, store_cap);
            if (!w) return -1;
            if (op == '<') {
                if (cmds[cur].infile) return -1;
                cmds[cur].infile = w;
            } else {
                if (cmds[cur].outfile) return -1;
                cmds[cur].outfile = w; cmds[cur].append = append;
            }
            continue;
        }
        if (cmds[cur].argc >= ARGS_MAX - 1) return -1;
        char *w = read_word(src, &i, store, &sp, store_cap);
        if (!w) return -1;
        cmds[cur].argv[cmds[cur].argc++] = w;
        cmds[cur].argv[cmds[cur].argc] = NULL;
    }
    if (cmds[cur].argc == 0) return -1;
    return 0;
}

static shell_job_t *job_alloc(void) {
    for (int i = 0; i < MAX_JOBS; i++) if (!jobs[i].used) {
        for (int z = 0; z < (int)sizeof(jobs[i]); z++) ((char*)&jobs[i])[z] = 0;
        jobs[i].used = 1;
        jobs[i].id = next_job_id++;
        return &jobs[i];
    }
    return NULL;
}

static shell_job_t *job_find(int id) {
    if (id < 0) id = -id;
    for (int i = 0; i < MAX_JOBS; i++) if (jobs[i].used && jobs[i].id == id) return &jobs[i];
    return NULL;
}

static void jobs_clear_foreground(void) {
    syscall(SYS_SETFGPIDS, 0, 0, 0);
}

static void set_foreground(shell_job_t *j) {
    int pids[MAX_JOB_PIDS], n = 0;
    if (!j) { jobs_clear_foreground(); return; }
    for (int i = 0; i < j->npids; i++) if (!j->done[i] && j->pids[i] > 0) pids[n++] = j->pids[i];
    syscall(SYS_SETFGPIDS, (long)pids, n, 0);
}

static int task_states(int *pids, int n, int *done, int *stopped) {
    struct {
        unsigned long t_pid, t_ppid, t_state;
        char t_name[64];
    } tasks[TASK_MAX];
    long count = syscall(SYS_TASKLIST, (long)tasks, TASK_MAX, 0);
    int all_done = 1, any_stopped = 0;
    for (int i = 0; i < n; i++) {
        if (done[i]) continue;
        int found = 0;
        for (long k = 0; k < count; k++) {
            if ((int)tasks[k].t_pid == pids[i]) {
                found = 1;
                if (tasks[k].t_state == PROC_ZOMBIE) {
                    int status = 0;
                    syscall(SYS_WAITPID, pids[i], (long)&status, 0);
                    done[i] = 1;
                } else if (tasks[k].t_state == PROC_STOPPED) {
                    any_stopped = 1;
                    all_done = 0;
                } else {
                    all_done = 0;
                }
                break;
            }
        }
        if (!found) done[i] = 1;
    }
    for (int i = 0; i < n; i++) if (!done[i]) all_done = 0;
    *stopped = any_stopped;
    return all_done;
}

static void job_update(shell_job_t *j) {
    if (!j || !j->used) return;
    int stopped = 0;
    int all_done = task_states(j->pids, j->npids, j->done, &stopped);
    j->stopped = stopped;
    if (all_done) j->used = 0;
}

static void print_job_state(shell_job_t *j) {
    job_update(j);
    if (!j->used) return;
    write_c('['); write_digit(j->id); write_s("] ");
    if (j->stopped) write_s("Stopped   "); else write_s("Running   ");
    write_s(j->text); write_c('\n');
}

static void refresh_all_jobs(void) {
    for (int i = 0; i < MAX_JOBS; i++) {
        if (!jobs[i].used) continue;
        job_update(&jobs[i]);
    }
}

static int resume_job(shell_job_t *j) {
    if (!j || !j->used) return -1;
    for (int i = 0; i < j->npids; i++) {
        if (!j->done[i] && syscall(SYS_KILL, j->pids[i], SIGCONT, 0) < 0) return -1;
    }
    j->stopped = 0;
    return 0;
}

static void child_apply_redirection(shell_cmd_t *c) {
    if (c->infile) {
        int fd = syscall(SYS_OPEN, (long)c->infile, O_RDONLY, 0);
        if (fd < 0) { write_err("acsh: cannot open input "); write_err(c->infile); write_err("\n"); syscall(SYS_EXIT, 1, 0, 0); }
        syscall(SYS_DUP2, fd, 0, 0); syscall(SYS_CLOSE, fd, 0, 0);
    }
    if (c->outfile) {
        int flags = O_WRONLY | O_CREAT | (c->append ? O_APPEND : O_TRUNC);
        int fd = syscall(SYS_OPEN, (long)c->outfile, flags, 0);
        if (fd < 0) { write_err("acsh: cannot open output "); write_err(c->outfile); write_err("\n"); syscall(SYS_EXIT, 1, 0, 0); }
        syscall(SYS_DUP2, fd, 1, 0); syscall(SYS_CLOSE, fd, 0, 0);
    }
}

static int child_run_builtin(shell_cmd_t *c) {
    if (c->argc == 0) return 0;
    if (str_eq(c->argv[0], "echo")) {
        for (int i = 1; i < c->argc; i++) {
            if (i > 1) write_c(' ');
            const char *a = c->argv[i];
            if (str_eq(a, "$PATH")) write_s(path_env);
            else write_s(a);
        }
        write_c('\n');
        return 1;
    }
    return 0;
}

static int launch_job(shell_cmd_t *cmds, int ncmd, int bg, const char *text) {
    int pipefd[MAX_PIPE_FDS];
    int pipe_count = ncmd > 1 ? ncmd - 1 : 0;
    for (int i = 0; i < pipe_count; i++) {
        int fds[2];
        if (syscall(SYS_PIPE, (long)fds, 0, 0) < 0) {
            write_err("acsh: pipe: failed\n");
            for (int k = 0; k < i; k++) { syscall(SYS_CLOSE, pipefd[2*k], 0, 0); syscall(SYS_CLOSE, pipefd[2*k+1], 0, 0); }
            return -1;
        }
        pipefd[2*i] = fds[0]; pipefd[2*i + 1] = fds[1];
    }

    shell_job_t *j = job_alloc();
    if (!j) {
        write_err("acsh: too many jobs\n");
        for (int i = 0; i < pipe_count; i++) { syscall(SYS_CLOSE, pipefd[2*i], 0, 0); syscall(SYS_CLOSE, pipefd[2*i+1], 0, 0); }
        return -1;
    }
    str_copy(j->text, text, CMD_MAX);
    j->npids = 0;

    for (int i = 0; i < ncmd; i++) {
        long pid = syscall(SYS_FORK, 0, 0, 0);
        if (pid < 0) {
            write_err("acsh: fork failed\n");
            j->used = 0;
            for (int k = 0; k < pipe_count; k++) { syscall(SYS_CLOSE, pipefd[2*k], 0, 0); syscall(SYS_CLOSE, pipefd[2*k+1], 0, 0); }
            return -1;
        }
        if (pid == 0) {
            if (i > 0) syscall(SYS_DUP2, pipefd[2*(i-1)], 0, 0);
            if (i < ncmd - 1) syscall(SYS_DUP2, pipefd[2*i + 1], 1, 0);
            for (int k = 0; k < pipe_count; k++) {
                syscall(SYS_CLOSE, pipefd[2*k], 0, 0);
                syscall(SYS_CLOSE, pipefd[2*k+1], 0, 0);
            }
            child_apply_redirection(&cmds[i]);
            if (child_run_builtin(&cmds[i])) syscall(SYS_EXIT, 0, 0, 0);

            char full[128];
            if (path_lookup(cmds[i].argv[0], full, sizeof(full)) < 0) {
                write_err("acsh: "); write_err(cmds[i].argv[0]); write_err(": command not found\n");
                syscall(SYS_EXIT, 127, 0, 0);
            }
            syscall(SYS_EXEC, (long)full, (long)cmds[i].argv, 0);
            write_err("acsh: "); write_err(full); write_err(": exec failed\n");
            syscall(SYS_EXIT, 126, 0, 0);
        }
        if (j->npids < MAX_JOB_PIDS) j->pids[j->npids++] = (int)pid;
    }

    for (int i = 0; i < pipe_count; i++) { syscall(SYS_CLOSE, pipefd[2*i], 0, 0); syscall(SYS_CLOSE, pipefd[2*i+1], 0, 0); }

    if (bg) {
        write_c('['); write_digit(j->id); write_s("] ");
        write_digit(j->pids[j->npids - 1]); write_c('\n');
        return j->id;
    }

    set_foreground(j);
    for (;;) {
        int stopped = 0;
        int all_done = task_states(j->pids, j->npids, j->done, &stopped);
        if (stopped) {
            j->stopped = 1;
            jobs_clear_foreground();
            write_s("\n["); write_digit(j->id); write_s("] Stopped "); write_s(j->text); write_c('\n');
            return j->id;
        }
        if (all_done) {
            jobs_clear_foreground();
            j->used = 0;
            return 0;
        }
        for (volatile int spin = 0; spin < 50000; spin++); /* cooperative scheduler */
    }
}

static int builtin_parent(shell_cmd_t *c) {
    if (c->argc == 0) return 1;
    const char *cmd = c->argv[0];
    if (str_eq(cmd, "cd")) {
        if (c->infile || c->outfile) { write_err("acsh: cd: redirection not supported\n"); return 1; }
        const char *path = c->argc > 1 ? c->argv[1] : "/home/live";
        if (syscall(SYS_CHDIR, (long)path, 0, 0) < 0) {
            write_err("cd: "); write_err(path); write_err(": No such directory\n");
        }
        return 1;
    }
    if (str_eq(cmd, "export")) {
        if (c->argc > 1 && starts_with(c->argv[1], "PATH=")) str_copy(path_env, c->argv[1] + 5, sizeof(path_env));
        return 1;
    }
    if (str_eq(cmd, "exit") || str_eq(cmd, "quit")) {
        syscall(SYS_EXIT, 0, 0, 0); return 1;
    }
    if (str_eq(cmd, "help")) {
        write_s("Built-in: cd, clear, echo, exit, help, export, jobs, fg, bg\n");
        write_s("Bins: ls cat touch mkdir rm rmdir edit nano uname whoami id\n");
        write_s("      chmod chown passwd sudo tcc reboot poweroff gui ps kill ping tcpget hold\n");
        write_s("Pipes: cmd1 | cmd2 | cmd3\n");
        write_s("Redirection: < input, > output, >> append\n");
        write_s("Background: cmd &\n");
        write_s("Job control: jobs, fg N, bg N, Ctrl+C, Ctrl+Z\n");
        write_s("PATH: "); write_s(path_env); write_c('\n');
        return 1;
    }
    if (str_eq(cmd, "jobs")) {
        refresh_all_jobs();
        for (int i = 0; i < MAX_JOBS; i++) if (jobs[i].used) print_job_state(&jobs[i]);
        return 1;
    }
    if (str_eq(cmd, "fg") || str_eq(cmd, "bg")) {
        if (c->argc < 2) { write_err("acsh: "); write_err(cmd); write_err(": job id required\n"); return 1; }
        int id = 0; const char *s = c->argv[1]; if (*s == '%') s++;
        while (*s >= '0' && *s <= '9') { id = id * 10 + (*s++ - '0'); }
        shell_job_t *j = job_find(id);
        if (!j) { write_err("acsh: no such job\n"); return 1; }
        job_update(j);
        if (!j->used) { write_err("acsh: job already finished\n"); return 1; }
        if (resume_job(j) < 0) { write_err("acsh: cannot continue job\n"); return 1; }
        if (str_eq(cmd, "bg")) {
            write_c('['); write_digit(j->id); write_s("] "); write_s(j->text); write_c('\n');
            return 1;
        }
        set_foreground(j);
        for (;;) {
            int stopped = 0;
            int all_done = task_states(j->pids, j->npids, j->done, &stopped);
            if (stopped) {
                j->stopped = 1; jobs_clear_foreground();
                write_s("\n["); write_digit(j->id); write_s("] Stopped "); write_s(j->text); write_c('\n');
                return 1;
            }
            if (all_done) { jobs_clear_foreground(); j->used = 0; return 1; }
            for (volatile int spin = 0; spin < 50000; spin++);
        }
    }
    return 0;
}

void _start(void) {
    int fd = 0;
    write_s("Welcome to acsh!\n");
    hist_file_load();

    for (;;) {
        repl_prompt();
        pos = 0; hist_pos = 0; buf[0] = 0;

        for (;;) {
            int c;
            char ch;
            long rr = syscall(SYS_READ, fd, (long)&ch, 1);
            if (rr <= 0) continue;
            c = (unsigned char)ch;

            if (c == '\n') {
                write_c('\n');
                if (pos == 0) break;
                buf[pos] = 0;
                hist_push(buf); hist_file_append(buf);
                break;
            }
            if (c == '\b' || c == 127) {
                if (pos > 0) { pos--; write_s("\b \b"); hist_pos = 0; }
                continue;
            }
            /* PS/2 keyboard input arrives as KBD_ARROW_* bytes; serial
               terminals normally send ANSI ESC [ A/B sequences. Support both. */
            int history_direction = history_key_direction((unsigned char)c);
            if (history_direction > 0) { hist_move_up(); continue; }
            if (history_direction < 0) { hist_move_down(); continue; }
            if (c == '\033') {
                int c2 = (int)syscall(SYS_READ, fd, (long)&ch, 1); if (c2 <= 0) continue;
                if ((unsigned char)ch == '[') {
                    int c3 = (int)syscall(SYS_READ, fd, (long)&ch, 1); if (c3 <= 0) continue;
                    if ((unsigned char)ch == 'A') hist_move_up();
                    else if ((unsigned char)ch == 'B') hist_move_down();
                }
                continue;
            }
            if (c == 0x03) { write_s("^C\n"); pos = 0; buf[0] = 0; break; }
            if (c == 0x1A) { write_s("^Z\n"); pos = 0; buf[0] = 0; break; }
            if ((unsigned char)c < 32) continue;
            if (pos < CMD_MAX - 1) {
                buf[pos++] = (char)c;
                buf[pos] = 0;
                hist_pos = 0; /* editing a recalled command leaves history browsing */
                write_c((char)c);
            }
        }

        if (pos == 0) continue;

        char store[CMD_MAX];
        shell_cmd_t cmds[MAX_CMDS];
        int ncmd = 0, bg = 0;
        if (parse_line(buf, cmds, &ncmd, &bg, store, sizeof(store)) < 0) {
            write_err("acsh: syntax error\n");
            continue;
        }

        if (ncmd == 1 && !bg && builtin_parent(&cmds[0])) continue;
        if (ncmd == 1 && bg && (str_eq(cmds[0].argv[0], "cd") || str_eq(cmds[0].argv[0], "export") ||
                                 str_eq(cmds[0].argv[0], "jobs") || str_eq(cmds[0].argv[0], "fg") ||
                                 str_eq(cmds[0].argv[0], "bg"))) {
            write_err("acsh: built-in cannot run in background\n");
            continue;
        }
        refresh_all_jobs();
        launch_job(cmds, ncmd, bg, buf);
    }

    syscall(SYS_EXIT, 0, 0, 0);
}
