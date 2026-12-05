
#ifndef SHELL_H
#define SHELL_H
#include "../include/types.h"

#define SHELL_CMD_MAX  256
#define SHELL_ARGS_MAX 16

void shell_init(void);
void shell_run(void);
void shell_print_prompt(void);
void shell_exec(char* cmdline);
void shell_set_cwd(const char* path);
const char* shell_get_cwd(void);
int  history_count(void);
void history_get(int index, char* buf, size_t bufsize);
u8 shell_get_cursor_row(void);
u8 shell_get_cursor_col(void);

#endif