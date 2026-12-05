#define syscall pinex_syscall
#define _start cat_test_entry
#define cat_main test_cat_main
#include "userspace/bin/cat.c"
#undef _start
#undef syscall

#include <stdio.h>
#include <string.h>
#include <stdarg.h>

static const char *g_input;
static size_t g_input_pos;
static char g_output[1024];
static size_t g_output_len;

long pinex_syscall(long num, ...) {
    va_list ap;
    va_start(ap, num);
    long a1 = va_arg(ap, long);
    long a2 = va_arg(ap, long);
    long a3 = va_arg(ap, long);
    va_end(ap);

    if (num == SYS_READ) {
        char *dst = (char*)a2;
        size_t cap = (size_t)a3;
        size_t rem = strlen(g_input) - g_input_pos;
        size_t n = rem < cap ? rem : cap;
        memcpy(dst, g_input + g_input_pos, n);
        g_input_pos += n;
        return (long)n;
    }
    if (num == SYS_WRITE) {
        const char *src = (const char*)a2;
        size_t n = (size_t)a3;
        if (a1 != 1 || g_output_len + n >= sizeof(g_output)) return -1;
        memcpy(g_output + g_output_len, src, n);
        g_output_len += n;
        g_output[g_output_len] = 0;
        return (long)n;
    }
    return 0;
}

int main(void) {
    char *argv[] = {(char*)"cat", NULL};
    g_input = "hello from pipe\n";
    g_input_pos = 0;
    g_output_len = 0;
    g_output[0] = 0;

    if (test_cat_main(1, argv) != 0) return 1;
    if (strcmp(g_output, g_input) != 0) {
        printf("FAIL cat stdin: got '%s' expected '%s'\n", g_output, g_input);
        return 2;
    }
    puts("cat stdin regression: PASS");
    return 0;
}
