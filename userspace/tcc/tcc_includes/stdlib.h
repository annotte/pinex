#ifndef _STDLIB_H
#define _STDLIB_H
#include <stddef.h>
void *malloc(size_t size);
void free(void *ptr);
void *realloc(void *ptr, size_t new_size);
void *calloc(size_t nmemb, size_t size);
int atoi(const char *s);
long atol(const char *s);
long strtol(const char *nptr, char **endptr, int base);
unsigned long strtoul(const char *nptr, char **endptr, int base);
long long strtoll(const char *nptr, char **endptr, int base);
unsigned long long strtoull(const char *nptr, char **endptr, int base);
double strtod(const char *nptr, char **endptr);
void exit(int code);
int abs(int x);
void qsort(void *base, size_t nmemb, size_t size, int (*compar)(const void*, const void*));
int system(const char *cmd);
char *getenv(const char *name);
char *realpath(const char *path, char *resolved_path);
int execvp(const char *file, char *const argv[]);
#endif
