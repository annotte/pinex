#include "users.h"
#include <string.h>
#include <vga.h>
#include <process.h>
#include "vfs.h"

static user_t users[MAX_USERS];
static int user_count = 0;

static u32 hash_password(const char *pass) {
    u32 h = 5381;
    int c;
    while ((c = *pass++))
        h = ((h << 5) + h) + (u8)c;
    return h;
}

static void pass_make_hash(char *out, const char *password) {
    u32 h = hash_password(password ? password : "");
    out[0] = '0';
    out[1] = 'x';
    for (int i = 0; i < 8; i++) {
        u8 n = (h >> (28 - i * 4)) & 0xF;
        out[2 + i] = n < 10 ? (char)('0' + n) : (char)('a' + n - 10);
    }
    out[10] = 0;
}

static void user_set_hash(user_t *u, const char *password) {
    pass_make_hash(u->pass_hash, password);
}

void users_init(void) {
    kmemset(users, 0, sizeof(users));
    user_count = 0;

    user_t *r = &users[user_count++];
    r->uid = UID_ROOT;
    r->gid = GID_ROOT;
    kstrcpy(r->name, ROOT_USER_NAME);
    user_set_hash(r, ROOT_PASSWORD);
    kstrcpy(r->home_dir, "/root");
    kstrcpy(r->shell, "/pine/bin/acsh");

    user_t *l = &users[user_count++];
    l->uid = UID_LIVE;
    l->gid = GID_LIVE;
    kstrcpy(l->name, LIVE_USER_NAME);
    user_set_hash(l, LIVE_PASSWORD);
    kstrcpy(l->home_dir, "/home/live");
    kstrcpy(l->shell, "/pine/bin/acsh");

    vga_putln("[USERS] Accounts: root, live (live session)", ATTR_DEFAULT);
}

const user_t* user_by_uid(u32 uid) {
    for (int i = 0; i < user_count; i++)
        if (users[i].uid == uid) return &users[i];
    return NULL;
}

const user_t* user_by_name(const char *name) {
    if (!name) return NULL;
    for (int i = 0; i < user_count; i++)
        if (kstrcmp(users[i].name, name) == 0) return &users[i];
    return NULL;
}

bool user_check_pass(const user_t *u, const char *password) {
    if (!u) return false;
    char expect[32];
    pass_make_hash(expect, password);
    return kstrcmp(u->pass_hash, expect) == 0;
}

int user_set_pass(u32 uid, const char *password) {
    for (int i = 0; i < user_count; i++) {
        if (users[i].uid == uid) {
            user_set_hash(&users[i], password);
            return 0;
        }
    }
    return -1;
}

u32 user_get_default_uid(void) {
    return UID_LIVE;
}

bool user_is_privileged(u32 euid) {
    return euid == UID_ROOT;
}

const char* user_name_for_uid(u32 uid) {
    const user_t *u = user_by_uid(uid);
    return u ? u->name : "unknown";
}

int users_set_eids(u32 euid, u32 egid) {
    process_t *p = process_get_current();
    if (!p) return -1;
    p->euid = euid;
    p->egid = egid;
    return 0;
}

int users_set_ids(u32 uid, u32 gid, u32 euid, u32 egid) {
    process_t *p = process_get_current();
    if (!p) return -1;
    p->uid = uid;
    p->gid = gid;
    p->euid = euid;
    p->egid = egid;
    return 0;
}

int users_autologin_live(void) {
    const user_t *live = user_by_name(LIVE_USER_NAME);
    if (!live) return -1;
    return users_set_ids(live->uid, live->gid, live->uid, live->gid);
}

static bool path_has_prefix(const char *path, const char *prefix) {
    size_t plen = kstrlen(prefix);
    if (kstrncmp(path, prefix, plen) != 0) return false;
    return path[plen] == '\0' || path[plen] == '/';
}

int users_path_may_write(const char *abs_path) {
    if (!abs_path || !*abs_path) return VFS_ERR_INVAL;

    process_t *proc = process_get_current();
    if (!proc || user_is_privileged(proc->euid))
        return 0;

    if (kstrcmp(abs_path, "/") == 0)
        return VFS_ERR_PERM;

    if (path_has_prefix(abs_path, "/home/live") ||
        path_has_prefix(abs_path, "/tmp") ||
        path_has_prefix(abs_path, "/mnt"))
        return 0;

    static const char *protected[] = {
        "/boot", "/etc", "/pine", "/bin", "/sbin", "/lib", "/usr",
        "/var", "/proc", "/sys", "/dev", "/root", "/docs",
        NULL
    };

    for (int i = 0; protected[i]; i++) {
        if (path_has_prefix(abs_path, protected[i]))
            return VFS_ERR_PERM;
    }

    return 0;
}

int users_path_may_read(const char *abs_path) {
    if (!abs_path || !*abs_path) return VFS_ERR_INVAL;

    process_t *proc = process_get_current();
    if (!proc || user_is_privileged(proc->euid))
        return 0;

    if (path_has_prefix(abs_path, "/root"))
        return VFS_ERR_PERM;

    return 0;
}

int users_su_to_root(const char* password) {
    const user_t *root = user_by_name(ROOT_USER_NAME);
    if (!root || !user_check_pass(root, password))
        return -1;
    return users_set_eids(UID_ROOT, GID_ROOT);
}