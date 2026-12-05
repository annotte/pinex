#ifndef USERS_H
#define USERS_H

#include <types.h>

#define MAX_USERS 16
#define MAX_GROUPS 8

#define UID_ROOT 0
#define UID_LIVE 1000
#define GID_ROOT 0
#define GID_LIVE 1000

#define LIVE_USER_NAME  "live"
#define ROOT_USER_NAME  "root"
#define LIVE_PASSWORD   "live"
#define ROOT_PASSWORD   "root"

typedef struct {
    u32 uid;
    u32 gid;
    char name[32];
    char pass_hash[32];
    char home_dir[64];
    char shell[32];
} user_t;

typedef struct {
    u32 gid;
    char name[32];
} group_t;

void users_init(void);

const user_t* user_by_uid(u32 uid);
const user_t* user_by_name(const char *name);
bool user_check_pass(const user_t *u, const char *password);
int user_set_pass(u32 uid, const char *password);
u32 user_get_default_uid(void);
bool user_is_privileged(u32 euid);
const char* user_name_for_uid(u32 uid);
int users_autologin_live(void);
int users_set_eids(u32 euid, u32 egid);
int users_set_ids(u32 uid, u32 gid, u32 euid, u32 egid);
int users_path_may_write(const char *abs_path);
int users_path_may_read(const char *abs_path);
int users_su_to_root(const char* password);
#endif
