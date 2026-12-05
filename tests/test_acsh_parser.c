#define syscall pinex_syscall
#define _start acsh_entry
#include "userspace/bin/acsh.c"
#undef _start
#undef syscall
#include <stdio.h>
#include <stdarg.h>
long pinex_syscall(long num, ...) { (void)num; return -1; }

static int eq(const char *a, const char *b) { return str_eq(a,b); }
int main(void) {
    const char *tests[] = {
        "echo hello | cat",
        "cat < in.txt | grep foo > out.txt",
        "cat < in.txt | grep foo >> out.txt &",
        "echo \"a b\" | cat",
        "echo a\\ b > out",
    };
    for (int t = 0; t < 5; t++) {
        shell_cmd_t c[MAX_CMDS]; int n=0,bg=0; char store[CMD_MAX];
        if (parse_line(tests[t], c, &n, &bg, store, sizeof(store)) < 0) {
            printf("FAIL parse: %s\n", tests[t]); return 1;
        }
        printf("OK: %s\n", tests[t]);
        printf("  cmds=%d bg=%d\n", n,bg);
        for (int i=0;i<n;i++) {
            printf("  [%d]",i);
            for (int j=0;j<c[i].argc;j++) printf(" <%s>",c[i].argv[j]);
            if (c[i].infile) printf(" < %s",c[i].infile);
            if (c[i].outfile) printf(" %s %s",c[i].append?">>":">",c[i].outfile);
            printf("\n");
        }
    }
    shell_cmd_t c[MAX_CMDS]; int n=0,bg=0; char store[CMD_MAX];
    if (parse_line("echo x | cat < in > out", c,&n,&bg,store,sizeof(store))<0 || n!=2 || bg ||
        !eq(c[0].argv[0],"echo") || !eq(c[1].argv[0],"cat") || !eq(c[1].infile,"in") || !eq(c[1].outfile,"out")) return 2;
    if (parse_line("echo x | | cat", c,&n,&bg,store,sizeof(store))==0) return 3;

    /* History is stored newest-first. Up must walk older entries, and Down
       from the newest entry restores the unfinished line typed beforehand. */
    for (int i = 0; i < HIST_MAX; i++) history[i][0] = 0;
    hist_count = 0; hist_pos = 0;
    hist_push("older-command");
    hist_push("newest-command");
    str_copy(buf, "unfinished", CMD_MAX); pos = 10;
    if (history_key_direction(KBD_ARROW_UP) != 1 || history_key_direction(KBD_ARROW_DOWN) != -1) return 4;
    hist_move_up();
    if (!eq(buf, "newest-command") || hist_pos != 1) return 5;
    hist_move_up();
    if (!eq(buf, "older-command") || hist_pos != 2) return 6;
    hist_move_up();
    if (!eq(buf, "older-command") || hist_pos != 2) return 7;
    hist_move_down();
    if (!eq(buf, "newest-command") || hist_pos != 1) return 8;
    hist_move_down();
    if (!eq(buf, "unfinished") || pos != 10 || hist_pos != 0) return 9;
    hist_move_down();
    if (!eq(buf, "unfinished")) return 10;
    printf("acsh parser + history regression: PASS\n");
    return 0;
}
