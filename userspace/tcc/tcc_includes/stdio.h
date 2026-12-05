#ifndef _STDIO_H
#define _STDIO_H
#include <stddef.h>
#include <stdarg.h>
#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
typedef struct { int fd; int eof; int error; } FILE;
extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;
extern char **environ;
int printf(const char *fmt, ...);
int fprintf(void *stream, const char *fmt, ...);
int sprintf(char *buf, const char *fmt, ...);
int snprintf(char *buf, size_t max, const char *fmt, ...);
int vsnprintf(char *buf, size_t max, const char *fmt, va_list ap);
int vfprintf(void *stream, const char *fmt, va_list ap);
int vprintf(const char *fmt, va_list ap);
int sscanf(const char *str, const char *fmt, ...);
int puts(const char *s);
int putchar(int c);
int fputc(int c, void *stream);
int fgetc(void *stream);
int ungetc(int c, void *stream);
int feof(void *stream);
int ferror(void *stream);
int fseek(void *stream, long offset, int whence);
long ftell(void *stream);
int fflush(void *stream);
void *fopen(const char *path, const char *mode);
void *freopen(const char *path, const char *mode, void *stream);
void *fdopen(int fd, const char *mode);
int fclose(void *stream);
size_t fread(void *ptr, size_t size, size_t nmemb, void *stream);
size_t fwrite(const void *ptr, size_t size, size_t nmemb, void *stream);
char *fgets(char *s, int size, void *stream);
int fputs(const char *s, void *stream);
int remove(const char *path);
int rename(const char *old, const char *new_name);
void *tmpfile(void);
const char *tmpnam(char *buf);
#endif
