#ifndef _PINEX_STDLIB_H
#define _PINEX_STDLIB_H
void *malloc(unsigned long size);
void free(void *ptr);
void *realloc(void *ptr, unsigned long size);
void *calloc(unsigned long n, unsigned long size);
void exit(int code);
int atoi(const char *s);
long atol(const char *s);
long strtol(const char *s, char **end, int base);
unsigned long strtoul(const char *s, char **end, int base);
long long strtoll(const char *s, char **end, int base);
unsigned long long strtoull(const char *s, char **end, int base);
double strtod(const char *s, char **end);
int abs(int x);
int system(const char *cmd);
int execvp(const char *file, char *const argv[]);
#endif
