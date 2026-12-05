
#ifndef COMMANDS_H
#define COMMANDS_H
#include "../include/types.h"

typedef void (*cmd_fn_t)(int argc, char** argv);

typedef struct {
    const char* name;       
    const char* alias;
    const char* summary;
    cmd_fn_t    handler;
} cmd_entry_t;

void cmd_help    (int argc, char** argv);
void cmd_clear   (int argc, char** argv);
void cmd_version (int argc, char** argv);
void cmd_uname   (int argc, char** argv);
void cmd_reboot  (int argc, char** argv);
void cmd_shutdown(int argc, char** argv);
void cmd_about   (int argc, char** argv);
void cmd_whoami  (int argc, char** argv);
void cmd_hostname(int argc, char** argv);
void cmd_history (int argc, char** argv);
void cmd_env     (int argc, char** argv);
void cmd_pwd     (int argc, char** argv);
void cmd_ls      (int argc, char** argv);
void cmd_cd      (int argc, char** argv);
void cmd_mkdir   (int argc, char** argv);
void cmd_touch   (int argc, char** argv);
void cmd_cat     (int argc, char** argv);
void cmd_rm      (int argc, char** argv);
void cmd_tree    (int argc, char** argv);
void cmd_echo    (int argc, char** argv);
void cmd_uptime  (int argc, char** argv);
void cmd_mem     (int argc, char** argv);
void cmd_meminfo (int argc, char** argv);
void cmd_pine    (int argc, char** argv);
void cmd_nano    (int argc, char** argv);
void cmd_arch    (int argc, char** argv);
void cmd_ps      (int argc, char** argv);
void cmd_pipe    (int argc, char** argv);
void cmd_hexdump (int argc, char** argv);
void cmd_yes     (int argc, char** argv);
void cmd_gui     (int argc, char** argv);

extern const cmd_entry_t cmd_table[];
const cmd_entry_t* cmd_lookup(const char* name);
void cmd_history_push(const char* cmd);

#endif