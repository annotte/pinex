#include "syscall.h"
#include <stddef.h>

int strcasecmp(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return (unsigned char)ca - (unsigned char)cb;
        a++; b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

int strncasecmp(const char *a, const char *b, size_t n) {
    while (n && *a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return (unsigned char)ca - (unsigned char)cb;
        a++; b++; n--;
    }
    return n ? (unsigned char)*a - (unsigned char)*b : 0;
}

char *strcat(char *d, const char *s) {
    char *r = d;
    while (*d) d++;
    while ((*d++ = *s++));
    return r;
}

char *strncat(char *d, const char *s, size_t n) {
    char *r = d;
    while (*d) d++;
    while (n && *s) { *d++ = *s++; n--; }
    *d = 0;
    return r;
}

int strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && *a == *b) { a++; b++; n--; }
    return n ? (unsigned char)*a - (unsigned char)*b : 0;
}

char *strchr(const char *s, int c) {
    while (*s) {
        if (*s == (char)c) return (char*)s;
        s++;
    }
    return (c == 0) ? (char*)s : NULL;
}

char *strrchr(const char *s, int c) {
    const char *last = NULL;
    while (*s) {
        if (*s == (char)c) last = s;
        s++;
    }
    if (c == 0) return (char*)s;
    return (char*)last;
}

char *strstr(const char *h, const char *n) {
    if (!*n) return (char*)h;
    size_t nlen = 0;
    while (n[nlen]) nlen++;
    while (*h) {
        size_t i = 0;
        while (i < nlen && h[i] == n[i]) i++;
        if (i == nlen) return (char*)h;
        h++;
    }
    return NULL;
}

char *strpbrk(const char *s, const char *accept) {
    while (*s) {
        const char *a = accept;
        while (*a) {
            if (*s == *a) return (char*)s;
            a++;
        }
        s++;
    }
    return NULL;
}

char *strdup(const char *s) {
    size_t len = 0;
    while (s[len]) len++;
    char *d = malloc(len + 1);
    if (d) {
        for (size_t i = 0; i <= len; i++) d[i] = s[i];
    }
    return d;
}

char *strndup(const char *s, size_t n) {
    size_t len = 0;
    while (s[len] && len < n) len++;
    char *d = malloc(len + 1);
    if (d) {
        for (size_t i = 0; i < len; i++) d[i] = s[i];
        d[len] = 0;
    }
    return d;
}

char *strtok(char *str, const char *delim) {
    static char *last = NULL;
    if (str) last = str;
    if (!last) return NULL;

    while (*last) {
        int is_delim = 0;
        const char *d = delim;
        while (*d) {
            if (*last == *d) { is_delim = 1; break; }
            d++;
        }
        if (!is_delim) break;
        last++;
    }
    if (!*last) return NULL;

    char *token = last;
    while (*last) {
        const char *d = delim;
        while (*d) {
            if (*last == *d) {
                *last = 0;
                last++;
                return token;
            }
            d++;
        }
        last++;
    }
    return token;
}

int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *pa = a, *pb = b;
    while (n--) {
        if (*pa != *pb) return *pa - *pb;
        pa++; pb++;
    }
    return 0;
}

void *memmove(void *d, const void *s, size_t n) {
    unsigned char *dp = d;
    const unsigned char *sp = s;
    if (dp < sp) {
        while (n--) *dp++ = *sp++;
    } else {
        dp += n; sp += n;
        while (n--) *--dp = *--sp;
    }
    return d;
}

long strtol(const char *nptr, char **endptr, int base) {
    const char *s = nptr;
    long result = 0;
    int neg = 0;

    while (*s == ' ' || *s == '\t' || *s == '\n') s++;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') s++;

    if (base == 0) {
        if (*s == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
        else if (*s == '0') { base = 8; s++; }
        else base = 10;
    } else if (base == 16 && *s == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
    }

    while (*s) {
        int digit;
        if (*s >= '0' && *s <= '9') digit = *s - '0';
        else if (*s >= 'a' && *s <= 'z') digit = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'Z') digit = *s - 'A' + 10;
        else break;
        if (digit >= base) break;
        result = result * base + digit;
        s++;
    }

    if (endptr) *endptr = (char*)s;
    return neg ? -result : result;
}

unsigned long strtoul(const char *nptr, char **endptr, int base) {
    return (unsigned long)strtol(nptr, endptr, base);
}

double strtod(const char *nptr, char **endptr) {
    const char *s = nptr;
    double result = 0.0;
    double sign = 1.0;
    double frac = 0.1;

    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') { sign = -1.0; s++; }
    else if (*s == '+') s++;

    while (*s >= '0' && *s <= '9') {
        result = result * 10.0 + (*s - '0');
        s++;
    }
    if (*s == '.') {
        s++;
        while (*s >= '0' && *s <= '9') {
            result += (*s - '0') * frac;
            frac *= 0.1;
            s++;
        }
    }
    if (*s == 'e' || *s == 'E') {
        s++;
        int exp_sign = 1;
        int exp = 0;
        if (*s == '-') { exp_sign = -1; s++; }
        else if (*s == '+') s++;
        while (*s >= '0' && *s <= '9') { exp = exp * 10 + (*s - '0'); s++; }
        double mul = 1.0;
        for (int i = 0; i < exp; i++) mul *= 10.0;
        if (exp_sign < 0) result /= mul;
        else result *= mul;
    }

    if (endptr) *endptr = (char*)s;
    return sign * result;
}

void qsort(void *base, size_t nmemb, size_t size,
           int (*compar)(const void*, const void*)) {
    char *arr = base;
    for (size_t i = 1; i < nmemb; i++) {
        for (size_t j = i; j > 0; j--) {
            if (compar(arr + (j - 1) * size, arr + j * size) > 0) {
                for (size_t k = 0; k < size; k++) {
                    char t = arr[(j - 1) * size + k];
                    arr[(j - 1) * size + k] = arr[j * size + k];
                    arr[j * size + k] = t;
                }
            } else break;
        }
    }
}

long long strtoll(const char *nptr, char **endptr, int base) {
    return (long long)strtol(nptr, endptr, base);
}

unsigned long long strtoull(const char *nptr, char **endptr, int base) {
    return (unsigned long long)strtoul(nptr, endptr, base);
}

char *strerror(int errnum) {
    (void)errnum;
    return "error";
}

double ldexp(double x, int e) {
    double result = x;
    if (e > 0) { for (int i = 0; i < e; i++) result *= 2.0; }
    else { for (int i = 0; i < -e; i++) result /= 2.0; }
    return result;
}

float strtof(const char *nptr, char **endptr) {
    return (float)strtod(nptr, endptr);
}

long double strtold(const char *nptr, char **endptr) {
    return (long double)strtod(nptr, endptr);
}

