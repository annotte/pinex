#include "syscall.h"
#include <stddef.h>

typedef struct {
    char *buf;
    size_t pos;
    size_t max;
    int fd;
    int to_file;
} printf_state_t;

static void out_char(printf_state_t *st, char c) {
    if (st->to_file) {
        if (st->buf && st->pos < st->max) {
            st->buf[st->pos++] = c;
        }
    } else {
        write(st->fd, &c, 1);
    }
}

static void out_str(printf_state_t *st, const char *s, int len) {
    for (int i = 0; i < len; i++) out_char(st, s[i]);
}

static void out_pad(printf_state_t *st, char c, int count) {
    for (int i = 0; i < count; i++) out_char(st, c);
}

static int do_printf(printf_state_t *st, const char *fmt, __builtin_va_list ap) {
    int count = 0;
    char numbuf[32];

    while (*fmt) {
        if (*fmt != '%') {
            out_char(st, *fmt++);
            count++;
            continue;
        }
        fmt++;

        int left_align = 0;
        int pad_zero = 0;
        int long_flag = 0;
        int size_flag = 0;

        if (*fmt == '-') { left_align = 1; fmt++; }
        if (*fmt == '0') { pad_zero = 1; fmt++; }

        int width = 0;
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }

        if (*fmt == 'l') { long_flag = 1; fmt++; }
        if (*fmt == 'z') { size_flag = 1; fmt++; }

        switch (*fmt) {
        case 'd': case 'i': {
            long val;
            if (long_flag) val = __builtin_va_arg(ap, long);
            else val = __builtin_va_arg(ap, int);
            if (val < 0) {
                out_char(st, '-');
                count++;
                val = -val;
                width--;
            }
            int pos = 0;
            if (val == 0) numbuf[pos++] = '0';
            else {
                unsigned long uv = (unsigned long)val;
                while (uv) { numbuf[pos++] = '0' + uv % 10; uv /= 10; }
            }
            for (int i = 0; i < pos / 2; i++) {
                char t = numbuf[i]; numbuf[i] = numbuf[pos - 1 - i]; numbuf[pos - 1 - i] = t;
            }
            numbuf[pos] = 0;
            if (!left_align && pad_zero) out_pad(st, '0', width - pos);
            else if (!left_align) out_pad(st, ' ', width - pos);
            out_str(st, numbuf, pos);
            if (left_align) out_pad(st, ' ', width - pos);
            count += pos;
            break;
        }
        case 'u': {
            unsigned long val;
            if (long_flag) val = __builtin_va_arg(ap, unsigned long);
            else val = __builtin_va_arg(ap, unsigned int);
            int pos = 0;
            if (val == 0) numbuf[pos++] = '0';
            else { while (val) { numbuf[pos++] = '0' + val % 10; val /= 10; } }
            for (int i = 0; i < pos / 2; i++) {
                char t = numbuf[i]; numbuf[i] = numbuf[pos - 1 - i]; numbuf[pos - 1 - i] = t;
            }
            numbuf[pos] = 0;
            if (!left_align) out_pad(st, pad_zero ? '0' : ' ', width - pos);
            out_str(st, numbuf, pos);
            if (left_align) out_pad(st, ' ', width - pos);
            count += pos;
            break;
        }
        case 'x': case 'X': {
            unsigned long val;
            if (long_flag) val = __builtin_va_arg(ap, unsigned long);
            else val = __builtin_va_arg(ap, unsigned int);
            const char *hex = (*fmt == 'X') ? "0123456789ABCDEF" : "0123456789abcdef";
            int pos = 0;
            if (val == 0) numbuf[pos++] = '0';
            else { while (val) { numbuf[pos++] = hex[val & 0xF]; val >>= 4; } }
            for (int i = 0; i < pos / 2; i++) {
                char t = numbuf[i]; numbuf[i] = numbuf[pos - 1 - i]; numbuf[pos - 1 - i] = t;
            }
            numbuf[pos] = 0;
            if (!left_align) out_pad(st, pad_zero ? '0' : ' ', width - pos);
            out_str(st, numbuf, pos);
            if (left_align) out_pad(st, ' ', width - pos);
            count += pos;
            break;
        }
        case 'p': {
            unsigned long val = (unsigned long)__builtin_va_arg(ap, void*);
            const char *hex = "0123456789abcdef";
            out_char(st, '0'); out_char(st, 'x');
            int pos = 0;
            if (val == 0) numbuf[pos++] = '0';
            else { while (val) { numbuf[pos++] = hex[val & 0xF]; val >>= 4; } }
            while (pos < 16) { out_char(st, '0'); count++; }
            for (int i = 0; i < pos / 2; i++) {
                char t = numbuf[i]; numbuf[i] = numbuf[pos - 1 - i]; numbuf[pos - 1 - i] = t;
            }
            out_str(st, numbuf, pos);
            count += pos + 2;
            break;
        }
        case 's': {
            const char *s = __builtin_va_arg(ap, const char*);
            if (!s) s = "(null)";
            int len = 0;
            while (s[len]) len++;
            if (!left_align) out_pad(st, ' ', width - len);
            out_str(st, s, len);
            if (left_align) out_pad(st, ' ', width - len);
            count += len;
            break;
        }
        case 'c': {
            char c = (char)__builtin_va_arg(ap, int);
            out_char(st, c);
            count++;
            break;
        }
        case '%': {
            out_char(st, '%');
            count++;
            break;
        }
        case 'n': {
            int *p = __builtin_va_arg(ap, int*);
            if (p) *p = count;
            break;
        }
        default:
            out_char(st, '%');
            out_char(st, *fmt);
            count += 2;
            break;
        }
        fmt++;
    }
    return count;
}

int printf(const char *fmt, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    printf_state_t st = {0, 0, 0, 1, 0};
    int ret = do_printf(&st, fmt, ap);
    __builtin_va_end(ap);
    return ret;
}

int sprintf(char *buf, const char *fmt, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    printf_state_t st = {buf, 0, (size_t)-1, 0, 1};
    int ret = do_printf(&st, fmt, ap);
    buf[ret] = 0;
    __builtin_va_end(ap);
    return ret;
}

int snprintf(char *buf, size_t max, const char *fmt, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    printf_state_t st = {buf, 0, max > 0 ? max - 1 : 0, 0, 1};
    int ret = do_printf(&st, fmt, ap);
    if (max > 0) buf[ret < (int)max ? ret : max - 1] = 0;
    __builtin_va_end(ap);
    return ret;
}

static int stream_fd(void *stream) {
    if (!stream) return 1;
    return ((int*)stream)[0];
}

int fprintf(void *stream, const char *fmt, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    printf_state_t st = {0, 0, 0, stream_fd(stream), 0};
    int ret = do_printf(&st, fmt, ap);
    __builtin_va_end(ap);
    return ret;
}

int puts(const char *s) {
    int len = 0;
    while (s[len]) len++;
    write(1, s, len);
    write(1, "\n", 1);
    return len + 1;
}

int putchar(int c) {
    char ch = (char)c;
    return (int)write(1, &ch, 1);
}

int vsnprintf(char *buf, unsigned long max, const char *fmt, __builtin_va_list ap) {
    printf_state_t st = {buf, 0, max > 0 ? max - 1 : 0, 0, 1};
    int ret = do_printf(&st, fmt, ap);
    if (max > 0) buf[ret < (int)max ? ret : max - 1] = 0;
    return ret;
}

int vfprintf(void *stream, const char *fmt, __builtin_va_list ap) {
    printf_state_t st = {0, 0, 0, stream_fd(stream), 0};
    return do_printf(&st, fmt, ap);
}

int vprintf(const char *fmt, __builtin_va_list ap) {
    printf_state_t st = {0, 0, 0, 1, 0};
    return do_printf(&st, fmt, ap);
}

int sscanf(const char *str, const char *fmt, ...) {
    (void)str; (void)fmt;
    return 0;
}
