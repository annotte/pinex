

#include "vfs.h"
#include <string.h>
#include <mm.h>
#include <vga.h>
#include <process.h>
#include <io.h>
#include <block.h>

#define MAX_INODES 256
#define VFS_O_APPEND 0x0400u
static struct vfs_inode inodes[MAX_INODES];
static u32 next_inode = 1;  

/* Default file descriptor table used in kernel mode and as the seed for
   the first user process. Every user process gets its own dynamic table
   (process_t->files) so dup2/close in one process never disturbs another. */
static struct vfs_file boot_files[VFS_MAX_OPEN];

static struct vfs_mount mounts[VFS_MAX_MOUNTS];

/* Forward declarations (pipe section is defined further down but is used
   by vfs_close/vfs_dup2 for ref-counting the shared pipe buffers). */
static struct vfs_file_ops pipe_read_ops;
static struct vfs_file_ops pipe_write_ops;
static void pipe_retain(struct vfs_file *f);
static void pipe_release(struct vfs_file *f);
static void vfs_free_file_data(struct vfs_inode *inode);
static int vfs_ensure_file_capacity(struct vfs_inode *inode, u32 need);

static struct vfs_inode* get_inode(u32 ino) {
    if (ino == 0 || ino >= MAX_INODES) return NULL;
    if (inodes[ino].ino == 0) return NULL;
    return &inodes[ino];
}

static struct vfs_inode* create_inode(u32 mode, u32 parent) {
    if (next_inode >= MAX_INODES) return NULL;
    
    struct vfs_inode *inode = &inodes[next_inode];
    kmemset(inode, 0, sizeof(struct vfs_inode));
    inode->ino = next_inode;
    inode->mode = mode;
    inode->parent = parent;
    inode->uid = process_get_current() ? process_get_current()->euid : 0;
    inode->gid = process_get_current() ? process_get_current()->egid : 0;
    inode->entry_count = 0;
    inode->file_data = NULL;
    inode->data_capacity = 0;
    
    if VFS_IS_DIR(mode) {
        
        kstrcpy(inode->entries[0].name, ".");
        inode->entries[0].inode_num = next_inode;
        kstrcpy(inode->entries[1].name, "..");
        inode->entries[1].inode_num = parent;
        inode->entry_count = 2;
    }
    
    next_inode++;
    return inode;
}

static int find_entry(struct vfs_inode *dir, const char *name) {
    if (!VFS_IS_DIR(dir->mode)) return -1;
    int count = dir->entry_count;
    if (count < 0) count = 0;
    if (count > 64) count = 64;
    for (int i = 0; i < count; i++) {
        if (kstrcmp(dir->entries[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static int add_entry(struct vfs_inode *dir, const char *name, u32 inode_num) {
    if (!VFS_IS_DIR(dir->mode)) return -1;
    int count = dir->entry_count;
    if (count < 0) count = 0;
    if (count > 64) count = 64;
    if (count >= 64) return -1;
    if (find_entry(dir, name) >= 0) return -1;
    
    kstrcpy(dir->entries[count].name, name);
    dir->entries[count].inode_num = inode_num;
    dir->entry_count = count + 1;
    return 0;
}

static int vfs_dir_contains(struct vfs_inode *dir, const char *name) {
    if (!dir || !name) return 0;
    if (find_entry(dir, name) >= 0) return 1;
    if (dir->ops && dir->ops->find) {
        size_t ino = 0;
        return dir->ops->find(dir, name, &ino) == VFS_OK;
    }
    return 0;
}

static int vfs_cache_add_child(struct vfs_inode *dir, const char *name, u32 ino) {
    if (!dir) return VFS_ERR_INVAL;
    if (dir->entry_count >= 64 && dir->ops && dir->ops->find && dir->ops->readdir)
        return VFS_OK; /* filesystem callbacks provide the overflow view */
    return add_entry(dir, name, ino) == 0 ? VFS_OK : VFS_ERR_FULL;
}

static void vfs_cache_remove_child(struct vfs_inode *dir, const char *name, u32 ino) {
    if (!dir) return;
    for (int i = 0; i < dir->entry_count && i < 64; ++i) {
        if ((name && kstrcmp(dir->entries[i].name, name) == 0) ||
            (ino && dir->entries[i].inode_num == ino)) {
            for (int j = i; j < dir->entry_count - 1; ++j)
                dir->entries[j] = dir->entries[j + 1];
            dir->entry_count--;
            return;
        }
    }
}

static int vfs_split_parent(const char *resolved, char *parent_path,
                            char *name) {
    if (!resolved || !parent_path || !name) return VFS_ERR_INVAL;
    const char *last = NULL;
    for (const char *p = resolved; *p; ++p) if (*p == '/') last = p;
    if (!last || !last[1]) return VFS_ERR_INVAL;
    size_t plen = (size_t)(last - resolved);
    if (plen == 0) kstrcpy(parent_path, "/");
    else {
        if (plen >= VFS_MAX_PATH) return VFS_ERR_INVAL;
        kstrncpy(parent_path, resolved, plen);
        parent_path[plen] = 0;
    }
    if (kstrlen(last + 1) >= VFS_MAX_NAME) return VFS_ERR_INVAL;
    kstrcpy(name, last + 1);
    return VFS_OK;
}

static int path_prefix_mount_match(const char *path, const char *mount_path) {
    if (!path || !mount_path || !mount_path[0]) return 0;
    if (kstrcmp(mount_path, "/") == 0) return 1;
    size_t n = kstrlen(mount_path);
    if (kstrncmp(path, mount_path, n) != 0) return 0;
    return path[n] == '\0' || path[n] == '/';
}

static struct vfs_mount *find_best_mount(const char *path) {
    struct vfs_mount *best = NULL;
    size_t best_len = 0;
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (!mounts[i].in_use || !mounts[i].root) continue;
        if (!path_prefix_mount_match(path, mounts[i].path)) continue;
        size_t n = kstrlen(mounts[i].path);
        if (!best || n > best_len) { best = &mounts[i]; best_len = n; }
    }
    return best;
}

static struct vfs_inode *load_mount_child(struct vfs_inode *dir, const char *name) {
    if (!dir || !VFS_IS_DIR(dir->mode)) return NULL;

    /* Filesystem directories may have their entries cached in the VFS inode.
       Prefer that cache before invoking filesystem-specific callbacks. */
    int idx = find_entry(dir, name);
    if (idx >= 0) {
        if (dir->mount && dir->mount->fs_ops && dir->mount->fs_ops->load_inode) {
            struct vfs_inode *out = NULL;
            if (dir->mount->fs_ops->load_inode(dir->mount,
                                                dir->entries[idx].inode_num, &out) == VFS_OK) {
                if (out) out->parent = dir->ino;
                return out;
            }
        }
        return get_inode(dir->entries[idx].inode_num);
    }

    if (dir->mount && dir->mount->fs_ops && dir->mount->fs_ops->load_inode &&
        dir->ops && dir->ops->find) {
        size_t ino = 0;
        if (dir->ops->find(dir, name, &ino) != VFS_OK) return NULL;
        struct vfs_inode *out = NULL;
        if (dir->mount->fs_ops->load_inode(dir->mount, (u32)ino, &out) != VFS_OK) return NULL;
        if (out) out->parent = dir->ino;
        return out;
    }
    return NULL;
}

static struct vfs_inode* resolve_path(const char *path) {
    if (!path || !*path) return NULL;
    struct vfs_mount *mount = find_best_mount(path);
    if (!mount) return NULL;

    struct vfs_inode *current = mount->root;
    if (!current) return NULL;
    if (kstrcmp(mount->path, "/") == 0 && kstrcmp(path, "/") == 0) return current;
    if (kstrcmp(path, mount->path) == 0) return current;

    const char *p = path + kstrlen(mount->path);
    while (*p == '/') p++;
    while (*p) {
        char token[VFS_MAX_NAME];
        int i = 0;
        while (*p && *p != '/' && i < VFS_MAX_NAME - 1) token[i++] = *p++;
        token[i] = '\0';
        while (*p == '/') p++;
        if (kstrcmp(token, ".") == 0) continue;
        if (kstrcmp(token, "..") == 0) {
            if (current != mount->root && current->parent && current->parent != current->ino) {
                if (mount->fs_ops && mount->fs_ops->load_inode) {
                    struct vfs_inode *parent = NULL;
                    if (mount->fs_ops->load_inode(mount, current->parent, &parent) == VFS_OK && parent) {
                        parent->parent = (current->parent == mount->root->ino) ? mount->root->ino : parent->parent;
                        current = parent;
                    }
                }
            }
            continue;
        }
        current = load_mount_child(current, token);
        if (!current) return NULL;
    }
    return current;
}

extern struct vfs_file_ops* tty_get_ops(void);
extern struct vfs_file_ops* fb_get_ops(void);
void vfs_resolve_path(const char *path, char *resolved) {
    if (!path || !resolved) return;
    if (!*path) { resolved[0] = '\0'; return; }
    if (path[0] == '/') {
        kstrncpy(resolved, path, VFS_MAX_PATH);
        resolved[VFS_MAX_PATH - 1] = '\0';
        return;
    }
    process_t *p = process_get_current();
    if (p && p->cwd[0]) {
        kstrncpy(resolved, p->cwd, VFS_MAX_PATH);
        u64 len = kstrlen(resolved);
        if (len > 0 && len + 1 < VFS_MAX_PATH && resolved[len - 1] != '/') {
            resolved[len++] = '/';
            resolved[len] = '\0';
        }
        const char *s = path;
        while (len + 1 < VFS_MAX_PATH && *s) {
            resolved[len++] = *s++;
        }
        resolved[len] = '\0';
    } else {
        kstrncpy(resolved, path, VFS_MAX_PATH);
        resolved[VFS_MAX_PATH - 1] = '\0';
    }
}

static void dbg_vfs(const char *s) {
    (void)s;
}

int vfs_init(void) {
    kmemset(boot_files, 0, sizeof(boot_files));
    kmemset(mounts, 0, sizeof(mounts));
    kmemset(inodes, 0, sizeof(inodes));
    
    
    struct vfs_inode *root = create_inode(VFS_TYPE_DIR | VFS_PERM_RWX_U | VFS_PERM_GR | VFS_PERM_OR | VFS_PERM_GX | VFS_PERM_OX, 0);
    if (!root) return VFS_ERR_NOMEM;
    
    
    struct vfs_inode *home = create_inode(VFS_TYPE_DIR | VFS_PERM_RWX_U | VFS_PERM_GR | VFS_PERM_OR | VFS_PERM_GX | VFS_PERM_OX, root->ino);
    add_entry(root, "home", home->ino);
    
    
    struct vfs_inode *live = create_inode(VFS_TYPE_DIR | VFS_PERM_RWX_U | VFS_PERM_GR | VFS_PERM_OR | VFS_PERM_GX | VFS_PERM_OX, home->ino);
    live->uid = 1000;
    live->gid = 1000;
    add_entry(home, "live", live->ino);
    
    
    const char* dirs[] = {"boot", "etc", "var", "tmp", "proc", "dev", "docs", "pine", "bin", "mnt", "media"};
    struct vfs_inode *dev = NULL;
    for (int i = 0; i < 11; i++) {
        u32 mode = VFS_TYPE_DIR | VFS_PERM_RWX_U | VFS_PERM_GR | VFS_PERM_OR | VFS_PERM_GX | VFS_PERM_OX;
        
        if (kstrcmp(dirs[i], "tmp") == 0)
            mode |= VFS_PERM_GW | VFS_PERM_OW;
        struct vfs_inode *dir = create_inode(mode, root->ino);
        if (!dir) continue;
        add_entry(root, dirs[i], dir->ino);
        if (kstrcmp(dirs[i], "dev") == 0) {
            dev = dir;
        }
    }
    
    
    if (dev) {
        for (int i = 0; i < 6; i++) {
            char tty_name[8];
            tty_name[0] = 't'; tty_name[1] = 't'; tty_name[2] = 'y';
            tty_name[3] = '0' + i;
            tty_name[4] = '\0';
            struct vfs_inode *tty = create_inode(VFS_TYPE_CHR | VFS_PERM_R | VFS_PERM_W | VFS_PERM_GR | VFS_PERM_GW | VFS_PERM_OR | VFS_PERM_OW, dev->ino);
            if (tty) {
                tty->data = tty_get_ops();
                add_entry(dev, tty_name, tty->ino);
            }
        }
        
        struct vfs_inode *com1 = create_inode(VFS_TYPE_CHR | VFS_PERM_RWX_ALL, dev->ino);
        if (com1) {
            com1->data = serial_get_ops();
            add_entry(dev, "com1", com1->ino);
        }
        
        struct vfs_inode *sda = create_inode(VFS_TYPE_BLK | VFS_PERM_R | VFS_PERM_W, dev->ino);
        if (sda) {
            add_entry(dev, "sda", sda->ino);
        }
        
        struct vfs_inode *sda1 = create_inode(VFS_TYPE_BLK | VFS_PERM_R | VFS_PERM_W, dev->ino);
        if (sda1) {
            add_entry(dev, "sda1", sda1->ino);
        }

        struct vfs_inode *hda = create_inode(VFS_TYPE_BLK | VFS_PERM_R | VFS_PERM_W, dev->ino);
        if (hda) {
            add_entry(dev, "hda", hda->ino);
        }

        struct vfs_inode *hda1 = create_inode(VFS_TYPE_BLK | VFS_PERM_R | VFS_PERM_W, dev->ino);
        if (hda1) {
            add_entry(dev, "hda1", hda1->ino);
        }

        struct vfs_inode *fb = create_inode(VFS_TYPE_CHR | VFS_PERM_R | VFS_PERM_W | VFS_PERM_GR | VFS_PERM_GW | VFS_PERM_OR | VFS_PERM_OW, dev->ino);
        if (fb) {
            fb->data = fb_get_ops();
            add_entry(dev, "fb0", fb->ino);
            vga_putln("[VFS] /dev/fb0 created", ATTR_DEFAULT);
        }
    }
    

    
    mounts[0].in_use = true;
    kstrcpy(mounts[0].path, "/");
    mounts[0].root = root;
    mounts[0].fs_ops = NULL;
    mounts[0].block_dev = NULL;
    mounts[0].data = NULL;
    mounts[0].read_only = false;
    
    vga_putln("[VFS] Initialized", ATTR_DEFAULT);
    vga_putln("[VFS] Root mounted at /", ATTR_DEFAULT);

    vfs_console_init();
    return VFS_OK;
}

/* Connect the three standard fds (0,1,2) to the system console (/dev/tty0)
 * so that shells and programs can simply use stdin/stdout/stderr. In the
 * graphical terminal these fds get redirected to a pty pipe via dup2. */
void vfs_console_init(void) {
    char resolved[VFS_MAX_PATH];
    vfs_resolve_path("/dev/tty0", resolved);
    struct vfs_inode *ino = resolve_path(resolved);
    if (!ino) return;
    struct vfs_file_ops *ops = (struct vfs_file_ops*)ino->data;
    for (int fd = 0; fd < 3; fd++) {
        kmemset(&boot_files[fd], 0, sizeof(boot_files[fd]));
        boot_files[fd].in_use = true;
        boot_files[fd].inode  = ino;
        boot_files[fd].ops    = ops;
        boot_files[fd].flags  = 0;
    }
}

/* Return the file descriptor table currently in effect for the running
   context: the current user process's own table if it has one (allocating
   and seeding it from the boot table on first use), else the kernel's
   static boot table. */
static struct vfs_file* proc_files(void) {
    process_t *p = process_get_current();
    if (p && p->is_user) {
        if (!p->files) {
            p->files = kmalloc(sizeof(struct vfs_file) * VFS_MAX_OPEN);
            if (p->files) {
                kmemset(p->files, 0, sizeof(struct vfs_file) * VFS_MAX_OPEN);
                kmemcpy(p->files, boot_files, sizeof(boot_files));
            }
        }
        return p->files;
    }
    return boot_files;
}

struct vfs_file* vfs_proc_files(void) {
    return proc_files();
}

struct vfs_file* vfs_get_file(int fd) {
    if (fd < 0 || fd >= VFS_MAX_OPEN) return NULL;
    struct vfs_file *t = proc_files();
    if (!t) return NULL;
    if (!t[fd].in_use) return NULL;
    return &t[fd];
}

bool vfs_check_permission(struct vfs_inode *inode, u32 access_type) {
    process_t *proc = process_get_current();
    if (!proc) return true;

    u32 euid = proc->euid;
    u32 egid = proc->egid;

    if (euid == 0) return true;

    u32 mode = inode->mode;
    u32 rbit, wbit, xbit;

    if (euid == inode->uid) {
        rbit = VFS_PERM_R; wbit = VFS_PERM_W; xbit = VFS_PERM_X;
    } else if (egid == inode->gid) {
        rbit = VFS_PERM_GR; wbit = VFS_PERM_GW; xbit = VFS_PERM_GX;
    } else {
        rbit = VFS_PERM_OR; wbit = VFS_PERM_OW; xbit = VFS_PERM_OX;
    }

    if ((access_type & 4) && !(mode & rbit)) return false;
    if ((access_type & 2) && !(mode & wbit)) return false;
    if ((access_type & 1) && !(mode & xbit)) return false;
    return true;
}

int vfs_chmod(const char *path, u32 mode) {
    char resolved[VFS_MAX_PATH];
    vfs_resolve_path(path, resolved);
    struct vfs_inode *inode = resolve_path(resolved);
    if (!inode) return VFS_ERR_NOTFOUND;
    if (inode->mount && inode->mount->read_only) return VFS_ERR_READONLY;
    if (!vfs_check_permission(inode, 2)) return VFS_ERR_PERM;
    inode->mode = (inode->mode & VFS_TYPE_MASK) | (mode & ~VFS_TYPE_MASK);
    return VFS_OK;
}

int vfs_chown(const char *path, u32 uid, u32 gid) {
    char resolved[VFS_MAX_PATH];
    vfs_resolve_path(path, resolved);
    struct vfs_inode *inode = resolve_path(resolved);
    if (!inode) return VFS_ERR_NOTFOUND;
    process_t *proc = process_get_current();
    if (!proc || proc->euid != 0) return VFS_ERR_PERM;
    if (inode->mount && inode->mount->read_only) return VFS_ERR_READONLY;
    if (uid != (u32)-1) inode->uid = uid;
    if (gid != (u32)-1) inode->gid = gid;
    return VFS_OK;
}

int vfs_open(const char *path, u32 flags) {
    if (!path) return VFS_ERR_INVAL;

    dbg_vfs("[VFS] open path=");
    dbg_vfs(path);

    char resolved[VFS_MAX_PATH];
    vfs_resolve_path(path, resolved);

    dbg_vfs(" resolved=");
    dbg_vfs(resolved);
    dbg_vfs("\n");

    struct vfs_file *t = proc_files();
    if (!t) return VFS_ERR_INVAL;

    int fd = -1;
    for (int i = 0; i < VFS_MAX_OPEN; i++) {
        if (i == 1 || i == 2) continue;
        if (!t[i].in_use) {
            fd = i;
            break;
        }
    }
    if (fd < 0) return VFS_ERR_FULL;

    struct vfs_inode *inode = resolve_path(resolved);
    if (!inode) {
        if (!(flags & 0x0100)) return VFS_ERR_NOTFOUND;

        char parent_path[VFS_MAX_PATH];
        char name[VFS_MAX_NAME];
        int split_rc = vfs_split_parent(resolved, parent_path, name);
        if (split_rc < 0) return split_rc;

        struct vfs_inode *parent = resolve_path(parent_path);
        if (!parent) return VFS_ERR_NOTFOUND;
        if (!VFS_IS_DIR(parent->mode)) return VFS_ERR_NOTDIR;
        if (parent->mount && parent->mount->read_only) return VFS_ERR_READONLY;
        if (!vfs_check_permission(parent, 2)) return VFS_ERR_PERM;
        if (vfs_dir_contains(parent, name)) return VFS_ERR_EXISTS;

        struct vfs_inode *new_file = NULL;
        if (parent->mount && parent->mount->fs_ops && parent->mount->fs_ops->create) {
            int cr = parent->mount->fs_ops->create(parent, name,
                VFS_TYPE_REG | VFS_PERM_DEFAULT, &new_file);
            if (cr != VFS_OK) return cr;
        } else {
            if (parent->mount) return VFS_ERR_READONLY;
            new_file = create_inode(VFS_TYPE_REG | VFS_PERM_DEFAULT, parent->ino);
            if (!new_file) return VFS_ERR_NOMEM;
        }
        if (!new_file) return VFS_ERR_IO;
        new_file->parent = parent->ino;
        inode = new_file;
        int cache_rc = vfs_cache_add_child(parent, name, inode->ino);
        if (cache_rc < 0 && !(parent->ops && parent->ops->find)) return cache_rc;
    }

    u32 need_perm = 0;
    u32 acc = flags & 3;
    if (acc == 0) need_perm |= 4;           
    else if (acc == 1) need_perm |= 2;      
    else need_perm |= 6;                    
    if (inode->mount && inode->mount->read_only && (need_perm & 2)) return VFS_ERR_READONLY;
    if (need_perm && !vfs_check_permission(inode, need_perm)) return VFS_ERR_PERM;

    if ((flags & 0x0200) && VFS_IS_REG(inode->mode)) {
        /* O_TRUNC changes persistent contents and therefore requires a
           write-capable open, even when the caller can read the file. */
        if ((flags & 3u) == 0) return VFS_ERR_PERM;
        if (inode->mount && inode->mount->read_only) return VFS_ERR_READONLY;
        if (!vfs_check_permission(inode, 2)) return VFS_ERR_PERM;
        if (inode->ops && inode->ops->write) {
            if (!inode->mount || !inode->mount->fs_ops || !inode->mount->fs_ops->truncate)
                return VFS_ERR_NOTSUP;
            int tr = inode->mount->fs_ops->truncate(inode);
            if (tr != VFS_OK) return tr;
        } else {
            inode->size = 0;
            vfs_free_file_data(inode);
        }
    }

    t[fd].in_use = true;
    kstrncpy(t[fd].name, path, VFS_MAX_NAME - 1);
    t[fd].name[VFS_MAX_NAME - 1] = '\0';
    t[fd].pos = 0;
    t[fd].flags = flags;
    t[fd].inode = inode;
    t[fd].data = NULL;
    if VFS_IS_CHR(inode->mode)
        t[fd].ops = (struct vfs_file_ops*)inode->data;
    else
        t[fd].ops = NULL;
    return fd;
}

int vfs_close(int fd) {
    struct vfs_file *file = vfs_get_file(fd);
    if (!file) return VFS_ERR_INVAL;
    
    if (file->ops && file->ops->close) {
        file->ops->close(file);
    }

    if (file->ops == &pipe_read_ops || file->ops == &pipe_write_ops)
        pipe_release(file);
    
    file->in_use = false;
    return VFS_OK;
}

static void vfs_free_file_data(struct vfs_inode *inode) {
    if (!inode) return;
    if (inode->file_data) {
        kfree(inode->file_data);
        inode->file_data = NULL;
    }
    inode->data_capacity = 0;
}

static int vfs_ensure_file_capacity(struct vfs_inode *inode, u32 need) {
    if (!inode) return VFS_ERR_INVAL;
    if (need == 0 || need <= inode->data_capacity) return VFS_OK;
    if (need > VFS_MAX_FILE_SIZE) return VFS_ERR_FULL;

    u32 old_cap = inode->data_capacity;
    u32 new_cap = old_cap ? old_cap : 4096;
    while (new_cap < need) {
        u32 next = new_cap * 2;
        if (next < new_cap || next > VFS_MAX_FILE_SIZE) {
            new_cap = VFS_MAX_FILE_SIZE;
            break;
        }
        new_cap = next;
    }

    void *p = krealloc(inode->file_data, new_cap);
    if (!p) return VFS_ERR_NOMEM;

    if (new_cap > old_cap)
        kmemset((u8*)p + old_cap, 0, new_cap - old_cap);

    inode->file_data = (char*)p;
    inode->data_capacity = new_cap;
    return VFS_OK;
}

int vfs_read(int fd, void *buf, size_t size) {
    struct vfs_file *file = vfs_get_file(fd);
    if (!file) return VFS_ERR_INVAL;

    /* Для файлов с кастомными ops (пайпы и др.) inode может быть NULL —
       обрабатываем через ops до проверки inode. */
    if (file->ops && file->ops->read)
        return file->ops->read(file, buf, size);

    if (!file->inode) return VFS_ERR_INVAL;

    if (file->inode->ops && file->inode->ops->read) {
        int got = file->inode->ops->read(file->inode, buf, size, file->pos);
        if (got < 0) return got;
        file->pos += (size_t)got;
        return got;
    }

    if (!vfs_check_permission(file->inode, 4)) return VFS_ERR_PERM;
    if VFS_IS_DIR(file->inode->mode) return VFS_ERR_ISDIR;
    if (file->inode->size == 0) return 0;

    if (!file->inode->file_data) return 0;

    size_t remaining = file->inode->size - file->pos;
    size_t to_read = size < remaining ? size : remaining;
    if (to_read > 0) {
        kmemcpy(buf, file->inode->file_data + file->pos, to_read);
        file->pos += to_read;
    }
    return (int)to_read;
}

int vfs_write(int fd, const void *buf, size_t size) {
    struct vfs_file *file = vfs_get_file(fd);
    if (!file) return VFS_ERR_INVAL;

    /* Для файлов с кастомными ops (пайпы и др.) inode может быть NULL. */
    if (file->ops && file->ops->write)
        return file->ops->write(file, buf, size);

    if (!file->inode) return VFS_ERR_INVAL;

    /* Filesystem-backed writes must obey both the open mode and inode/mount
       permissions before dispatching to the filesystem implementation. */
    if ((file->flags & 3u) == 0) return VFS_ERR_PERM;
    if (file->inode->mount && file->inode->mount->read_only) return VFS_ERR_READONLY;
    if (!vfs_check_permission(file->inode, 2)) return VFS_ERR_PERM;

    /* O_APPEND applies to every write, not merely to the initial open offset.
       This also handles several descriptors appending to the same inode. */
    if (file->flags & VFS_O_APPEND)
        file->pos = file->inode->size;

    if (file->inode->ops && file->inode->ops->write) {
        int wr = file->inode->ops->write(file->inode, buf, size, file->pos);
        if (wr > 0) file->pos += (size_t)wr;
        return wr;
    }

    if VFS_IS_DIR(file->inode->mode) return VFS_ERR_ISDIR;
    if (size == 0) return 0;

    if (file->pos >= VFS_MAX_FILE_SIZE) return VFS_ERR_FULL;
    if (size > (size_t)VFS_MAX_FILE_SIZE - file->pos)
        size = (size_t)VFS_MAX_FILE_SIZE - file->pos;
    if (size == 0) return VFS_ERR_FULL;

    u32 need = (u32)(file->pos + size);
    int cr = vfs_ensure_file_capacity(file->inode, need);
    if (cr != VFS_OK) return cr;

    kmemcpy(file->inode->file_data + file->pos, buf, size);
    file->pos += size;
    if (file->pos > file->inode->size)
        file->inode->size = (u32)file->pos;
    return (int)size;
}

int vfs_seek(int fd, size_t offset, int whence) {
    struct vfs_file *file = vfs_get_file(fd);
    if (!file || !file->inode) return VFS_ERR_INVAL;
    
    if (whence == VFS_SEEK_SET) {
        file->pos = offset;
    } else if (whence == VFS_SEEK_CUR) {
        file->pos += offset;
    } else if (whence == VFS_SEEK_END) {
        file->pos = file->inode->size + offset;
    }
    
    if (file->pos > file->inode->size) file->pos = file->inode->size;
    return VFS_OK;
}

int vfs_truncate(int fd) {
    struct vfs_file *file = vfs_get_file(fd);
    if (!file || !file->inode) return VFS_ERR_INVAL;
    if ((file->flags & 3u) == 0) return VFS_ERR_PERM;
    if (file->inode->mount && file->inode->mount->read_only) return VFS_ERR_READONLY;
    if (!vfs_check_permission(file->inode, 2)) return VFS_ERR_PERM;
    if (file->inode->ops && file->inode->ops->write) {
        if (!file->inode->mount || !file->inode->mount->fs_ops ||
            !file->inode->mount->fs_ops->truncate) return VFS_ERR_NOTSUP;
        int tr = file->inode->mount->fs_ops->truncate(file->inode);
        if (tr != VFS_OK) return tr;
        file->pos = 0;
        return VFS_OK;
    }
    file->pos = 0;
    file->inode->size = 0;
    vfs_free_file_data(file->inode);
    return VFS_OK;
}

int vfs_opendir(const char *path) {
    return vfs_open(path, 0);
}

int vfs_readdir(int fd, char *name, size_t *ino) {
    struct vfs_file *file = vfs_get_file(fd);
    if (!file || !file->inode) return VFS_ERR_INVAL;
    
    if (!VFS_IS_DIR(file->inode->mode)) return VFS_ERR_NOTDIR;
    
    if (file->inode->ops && file->inode->ops->readdir) {
        int r = file->inode->ops->readdir(file->inode, file->pos, name, ino);
        if (r == VFS_OK) file->pos++;
        return r;
    }
    if (file->inode->entry_count > 0 || file->inode->mount) {
        if (file->pos >= (size_t)file->inode->entry_count) return VFS_ERR_NOTFOUND;
    } else if (file->pos >= (size_t)file->inode->entry_count) {
        return VFS_ERR_NOTFOUND;
    }
    kstrcpy(name, file->inode->entries[file->pos].name);
    *ino = file->inode->entries[file->pos].inode_num;
    file->pos++;
    return VFS_OK;
}

int vfs_closedir(int fd) {
    return vfs_close(fd);
}

int vfs_stat(const char *path, struct vfs_inode *stat) {
    if (!stat) return VFS_ERR_INVAL;

    char resolved[VFS_MAX_PATH];
    vfs_resolve_path(path, resolved);

    struct vfs_inode *inode = resolve_path(resolved);
    if (!inode) return VFS_ERR_NOTFOUND;

    stat->ino = inode->ino;
    stat->size = inode->size;
    stat->mode = inode->mode;
    return VFS_OK;
}

int vfs_stat_by_ino(u32 ino, struct vfs_inode *stat) {
    if (!stat) return VFS_ERR_INVAL;
    
    struct vfs_inode *inode = get_inode(ino);
    if (!inode || inode->ino == 0) return VFS_ERR_NOTFOUND;
    
    stat->ino = inode->ino;
    stat->size = inode->size;
    stat->mode = inode->mode;
    return VFS_OK;
}

int vfs_mkdir(const char *path) {
    if (!path || !*path) return VFS_ERR_INVAL;

    char resolved[VFS_MAX_PATH], parent_path[VFS_MAX_PATH], name[VFS_MAX_NAME];
    vfs_resolve_path(path, resolved);
    int split_rc = vfs_split_parent(resolved, parent_path, name);
    if (split_rc < 0) return split_rc;

    struct vfs_inode *parent = resolve_path(parent_path);
    if (!parent) return VFS_ERR_NOTFOUND;
    if (!VFS_IS_DIR(parent->mode)) return VFS_ERR_NOTDIR;
    if (parent->mount && parent->mount->read_only) return VFS_ERR_READONLY;
    if (!vfs_check_permission(parent, 2)) return VFS_ERR_PERM;
    if (vfs_dir_contains(parent, name)) return VFS_ERR_EXISTS;

    u32 mode = VFS_TYPE_DIR | VFS_PERM_RWX_U | VFS_PERM_GR | VFS_PERM_OR |
               VFS_PERM_GX | VFS_PERM_OX;
    struct vfs_inode *new_dir = NULL;
    if (parent->mount && parent->mount->fs_ops && parent->mount->fs_ops->mkdir) {
        int rc = parent->mount->fs_ops->mkdir(parent, name, mode, &new_dir);
        if (rc != VFS_OK) return rc;
    } else {
        if (parent->mount) return VFS_ERR_READONLY;
        new_dir = create_inode(mode, parent->ino);
        if (!new_dir) return VFS_ERR_NOMEM;
    }
    if (!new_dir) return VFS_ERR_IO;
    new_dir->parent = parent->ino;
    int cache_rc = vfs_cache_add_child(parent, name, new_dir->ino);
    if (cache_rc < 0 && !(parent->ops && parent->ops->find)) return cache_rc;
    return VFS_OK;
}

int vfs_touch(const char *path) {
    if (!path || !*path) return VFS_ERR_INVAL;

    char resolved[VFS_MAX_PATH], parent_path[VFS_MAX_PATH], name[VFS_MAX_NAME];
    vfs_resolve_path(path, resolved);
    int split_rc = vfs_split_parent(resolved, parent_path, name);
    if (split_rc < 0) return split_rc;

    struct vfs_inode *parent = resolve_path(parent_path);
    if (!parent) return VFS_ERR_NOTFOUND;
    if (!VFS_IS_DIR(parent->mode)) return VFS_ERR_NOTDIR;
    if (parent->mount && parent->mount->read_only) return VFS_ERR_READONLY;
    if (!vfs_check_permission(parent, 2)) return VFS_ERR_PERM;
    if (vfs_dir_contains(parent, name)) return VFS_OK;

    u32 mode = VFS_TYPE_REG | VFS_PERM_RWX_U | VFS_PERM_GR | VFS_PERM_OR;
    struct vfs_inode *new_file = NULL;
    if (parent->mount && parent->mount->fs_ops && parent->mount->fs_ops->create) {
        int rc = parent->mount->fs_ops->create(parent, name, mode, &new_file);
        if (rc != VFS_OK) return rc;
    } else {
        if (parent->mount) return VFS_ERR_READONLY;
        new_file = create_inode(mode, parent->ino);
        if (!new_file) return VFS_ERR_NOMEM;
    }
    if (!new_file) return VFS_ERR_IO;
    new_file->parent = parent->ino;
    int cache_rc = vfs_cache_add_child(parent, name, new_file->ino);
    if (cache_rc < 0 && !(parent->ops && parent->ops->find)) return cache_rc;
    return VFS_OK;
}

int vfs_unlink(const char *path) {
    if (!path || !*path) return VFS_ERR_INVAL;

    char resolved[VFS_MAX_PATH], parent_path[VFS_MAX_PATH], name[VFS_MAX_NAME];
    vfs_resolve_path(path, resolved);
    int split_rc = vfs_split_parent(resolved, parent_path, name);
    if (split_rc < 0) return split_rc;

    struct vfs_inode *parent = resolve_path(parent_path);
    if (!parent) return VFS_ERR_NOTFOUND;
    if (!VFS_IS_DIR(parent->mode)) return VFS_ERR_NOTDIR;
    struct vfs_inode *target = resolve_path(resolved);
    if (!target) return VFS_ERR_NOTFOUND;
    if (target->mount && target->mount->read_only) return VFS_ERR_READONLY;
    if (!vfs_check_permission(parent, 2)) return VFS_ERR_PERM;

    if (parent->mount && parent->mount->fs_ops && parent->mount->fs_ops->unlink) {
        int rc = parent->mount->fs_ops->unlink(parent, name, target);
        if (rc != VFS_OK) return rc;
        vfs_cache_remove_child(parent, name, target->ino);
        return VFS_OK;
    }
    if (parent->mount) return VFS_ERR_READONLY;

    if VFS_IS_DIR(target->mode) {
        if (target->entry_count > 2) return VFS_ERR_EXISTS;
    }
    u32 target_ino = target->ino;
    target->size = 0;
    vfs_free_file_data(target);
    target->mode = 0;
    target->ino = 0;
    vfs_cache_remove_child(parent, name, target_ino);
    return VFS_OK;
}

int vfs_sync_block_devices(void)
{
    int failed = 0;
    for (int i = 0; i < BLOCK_MAX_DEVICES; ++i) {
        struct block_device *dev = block_get_by_index(i);
        if (!dev || dev->parent || !dev->ops || !dev->ops->ioctl) continue;
        if (block_ioctl(dev, BLOCK_IOCTL_FLUSH, NULL) < 0) failed = 1;
    }
    return failed ? VFS_ERR_IO : VFS_OK;
}

int vfs_mount_fs(const char *device, const char *path, struct vfs_fs_ops *fs_ops) {
    if (!path || !path[0] || !fs_ops) return VFS_ERR_INVAL;

    struct block_device *bdev = NULL;
    if (device) bdev = block_get(device);
    if (!bdev) return VFS_ERR_NOTFOUND;

    if (kstrcmp(path, "/") != 0) {
        struct vfs_inode *mp = resolve_path(path);
        if (!mp || !VFS_IS_DIR(mp->mode)) return VFS_ERR_NOTFOUND;
    }

    struct vfs_mount *mount = NULL;
    int slot = -1;
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (mounts[i].in_use && kstrcmp(mounts[i].path, path) == 0) return VFS_ERR_EXISTS;
        if (!mounts[i].in_use && slot < 0) slot = i;
    }
    if (kstrcmp(path, "/") == 0) slot = 0;
    if (slot < 0) return VFS_ERR_FULL;
    mount = &mounts[slot];
    kmemset(mount, 0, sizeof(*mount));
    kstrncpy(mount->path, path, VFS_MAX_PATH - 1);
    mount->path[VFS_MAX_PATH - 1] = '\0';
    mount->fs_ops = fs_ops;
    mount->block_dev = bdev;
    mount->data = NULL;
    mount->read_only = false;
    mount->in_use = true;

    if (fs_ops->mount) {
        int ret = fs_ops->mount(mount);
        if (ret != VFS_OK) { kmemset(mount, 0, sizeof(*mount)); return ret; }
    }
    if (!fs_ops->root || fs_ops->root(mount, &mount->root) != VFS_OK || !mount->root) {
        if (fs_ops->unmount) fs_ops->unmount(mount);
        kmemset(mount, 0, sizeof(*mount));
        return VFS_ERR_IO;
    }
    mount->root->mount = mount;

    vga_puts("[VFS] Mounted ", ATTR_DEFAULT);
    vga_puts(bdev->name, ATTR_DEFAULT);
    vga_puts(" at ", ATTR_DEFAULT);
    vga_putln(path, ATTR_DEFAULT);
    return VFS_OK;
}

int vfs_unmount(const char *path) {
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (mounts[i].in_use && kstrcmp(mounts[i].path, path) == 0) {
            /* Flush the mounted device (a partition forwards this to its parent)
             * before releasing filesystem state. A failed flush leaves the mount
             * active so the caller can retry instead of silently discarding it. */
            if (mounts[i].block_dev && mounts[i].block_dev->ops &&
                mounts[i].block_dev->ops->ioctl &&
                block_ioctl(mounts[i].block_dev, BLOCK_IOCTL_FLUSH, NULL) < 0)
                return VFS_ERR_IO;
            if (mounts[i].fs_ops && mounts[i].fs_ops->unmount)
                mounts[i].fs_ops->unmount(&mounts[i]);
            if (mounts[i].data)
                kfree(mounts[i].data);
            kmemset(&mounts[i], 0, sizeof(struct vfs_mount));
            vga_puts("[VFS] Unmounted ", ATTR_DEFAULT);
            vga_putln(path, ATTR_DEFAULT);
            return VFS_OK;
        }
    }
    return VFS_ERR_NOTFOUND;
}

int vfs_mknod(const char *path, u32 mode) {
    char dir_path[VFS_MAX_PATH];
    char name[VFS_MAX_NAME];
    int len = (int)kstrlen(path);
    if (len >= VFS_MAX_PATH) return VFS_ERR_INVAL;
    kstrncpy(dir_path, path, VFS_MAX_PATH - 1);

    
    int last_slash = -1;
    for (int i = 0; dir_path[i]; i++) {
        if (dir_path[i] == '/') last_slash = i;
    }
    if (last_slash < 0) return VFS_ERR_INVAL;
    kstrcpy(name, dir_path + last_slash + 1);
    if (last_slash == 0)
        dir_path[1] = '\0';
    else
        dir_path[last_slash] = '\0';

    struct vfs_inode *parent = resolve_path(dir_path);
    if (!parent) return VFS_ERR_NOTFOUND;
    if (!VFS_IS_DIR(parent->mode)) return VFS_ERR_NOTDIR;

    struct vfs_inode *inode = create_inode(mode, parent->ino);
    if (!inode) return VFS_ERR_NOMEM;
    return add_entry(parent, name, inode->ino);
}

/* === Pseudo-terminal pipe support (graphical terminal / pty) ===
 * A pipe is a shared kernel ring buffer with a read-end and a write-end.
 * Both ends share one struct pipe_buf. Reads/writes are blocking and
 * cooperative: when empty/full the calling process yields to the scheduler
 * (the peer runs and produces/consumes data). This is enough for a pty
 * where the emulator (writer of input / reader of output) and the shell
 * (reader of input / writer of output) are two different processes. */

#define PIPE_SIZE 8192
#define PIPE_WRITE_END 0x10000

struct pipe_buf {
    u8  data[PIPE_SIZE];
    u32 rpos;            /* index of next byte to read */
    u32 count;           /* number of bytes currently buffered */
    bool read_open;      /* still has at least one read-end ref */
    bool write_open;     /* still has at least one write-end ref */
    int  refs;           /* total vfs_file entries referencing this pipe */
    int  rd_refs;        /* read-end entries */
    int  wr_refs;        /* write-end entries */
};

static int pipe_read(struct vfs_file *file, void *buf, size_t size);
static int pipe_write(struct vfs_file *file, const void *buf, size_t size);
static int pipe_read_close(struct vfs_file *file);
static int pipe_write_close(struct vfs_file *file);

static struct vfs_file_ops pipe_read_ops = {
    .read  = pipe_read,
    .write = NULL,
    .seek  = NULL,
    .close = pipe_read_close,
};

static struct vfs_file_ops pipe_write_ops = {
    .read  = NULL,
    .write = pipe_write,
    .seek  = NULL,
    .close = pipe_write_close,
};

/* Count one more vfs_file entry referencing the pipe's shared buffer. */
static void pipe_retain(struct vfs_file *file) {
    struct pipe_buf *p = (struct pipe_buf*)file->data;
    if (!p) return;
    p->refs++;
    if (file->flags & PIPE_WRITE_END) p->wr_refs++;
    else p->rd_refs++;
}

/* Drop one reference; finally free the buffer when no entry is left.
   Closing the last read-end or write-end updates the peer visibility. */
static void pipe_release(struct vfs_file *file) {
    struct pipe_buf *p = (struct pipe_buf*)file->data;
    if (!p) return;
    p->refs--;
    if (file->flags & PIPE_WRITE_END) {
        p->wr_refs--;
        if (p->wr_refs <= 0) p->write_open = false;
    } else {
        p->rd_refs--;
        if (p->rd_refs <= 0) p->read_open = false;
    }
    if (p->refs <= 0) kfree(p);
}

static int pipe_read(struct vfs_file *file, void *buf, size_t size) {
    struct pipe_buf *p = (struct pipe_buf*)file->data;
    if (!p) return -1;
    while (p->count == 0) {
        if (!p->write_open) return -1;            /* EOF: writer closed */
        if (file->flags & 0x0004) return 0;       /* O_NONBLOCK: no data now */
        process_yield();
    }
    u32 n = p->count < size ? p->count : (u32)size;
    u8 *dst = (u8*)buf;
    for (u32 i = 0; i < n; i++)
        dst[i] = p->data[(p->rpos + i) % PIPE_SIZE];
    p->rpos = (p->rpos + n) % PIPE_SIZE;
    p->count -= n;
    process_wake_blocked();
    return (int)n;
}

static int pipe_write(struct vfs_file *file, const void *buf, size_t size) {
    struct pipe_buf *p = (struct pipe_buf*)file->data;
    if (!p) return -1;
    if (!p->read_open) return -1;       /* EPIPE: reader gone */
    u32 free = PIPE_SIZE - p->count;
    while (free == 0) {
        process_yield();
        free = PIPE_SIZE - p->count;
    }
    u32 n = free < size ? free : (u32)size;
    const u8 *src = (const u8*)buf;
    u32 wpos = (p->rpos + p->count) % PIPE_SIZE;
    for (u32 i = 0; i < n; i++)
        p->data[(wpos + i) % PIPE_SIZE] = src[i];
    p->count += n;
    process_wake_blocked();
    return (int)n;
}

static int pipe_read_close(struct vfs_file *file) {
    (void)file;
    return 0;   /* end-visibility is tracked by pipe_release refcounts */
}

static int pipe_write_close(struct vfs_file *file) {
    (void)file;
    return 0;
}

int vfs_pipe(int fds[2]) {
    struct vfs_file *t = proc_files();
    if (!t) return -1;

    struct pipe_buf *p = kmalloc(sizeof(struct pipe_buf));
    if (!p) return -1;
    kmemset(p, 0, sizeof(*p));
    p->read_open = true;
    p->write_open = true;

    int rfd = -1, wfd = -1;
    for (int i = 0; i < VFS_MAX_OPEN; i++) {
        if (!t[i].in_use) { rfd = i; break; }
    }
    if (rfd < 0) { kfree(p); return -1; }
    t[rfd].in_use = true;   /* резервируем read-end, чтобы write-end
                              не получил тот же самый fd */
    for (int i = 0; i < VFS_MAX_OPEN; i++) {
        if (!t[i].in_use) { wfd = i; break; }
    }
    if (wfd < 0) { t[rfd].in_use = false; kfree(p); return -1; }

    kmemset(&t[rfd], 0, sizeof(t[rfd]));
    kmemset(&t[wfd], 0, sizeof(t[wfd]));

    t[rfd].in_use = true;
    t[rfd].data   = p;
    t[rfd].flags  = 0;
    t[rfd].ops    = &pipe_read_ops;
    pipe_retain(&t[rfd]);

    t[wfd].in_use = true;
    t[wfd].data   = p;
    t[wfd].flags  = PIPE_WRITE_END;
    t[wfd].ops    = &pipe_write_ops;
    pipe_retain(&t[wfd]);

    fds[0] = rfd;
    fds[1] = wfd;
    return 0;
}

int vfs_dup2(int oldfd, int newfd) {
    struct vfs_file *t = proc_files();
    if (!t) return -1;
    struct vfs_file *o = vfs_get_file(oldfd);
    if (!o) return -1;
    if (newfd < 0 || newfd >= VFS_MAX_OPEN) return -1;
    if (oldfd == newfd) return newfd;

    /* If the destination slot is open, close it first. */
    if (t[newfd].in_use) {
        struct vfs_file *closing = &t[newfd];   /* may free t[oldfd]? no */
        if (closing->ops && closing->ops->close) closing->ops->close(closing);
        if (closing->ops == &pipe_read_ops || closing->ops == &pipe_write_ops)
            pipe_release(closing);
        kmemset(&t[newfd], 0, sizeof(t[newfd]));
    }

    t[newfd] = *o;
    t[newfd].in_use = false;       /* not counted until retain below */
    if (t[newfd].ops == &pipe_read_ops || t[newfd].ops == &pipe_write_ops)
        pipe_retain(&t[newfd]);
    t[newfd].in_use = true;
    return newfd;
}

/* Give the child process a copy of the current (parent) process's file
   table, incrementing pipe refs so shared pipe buffers survive either side
   closing its own copies. */
int vfs_proc_files_clone(void *child_proc) {
    process_t *child = (process_t*)child_proc;
    process_t *parent = process_get_current();
    if (!child) return -1;

    struct vfs_file *src;
    if (parent && parent->files) src = parent->files;
    else src = boot_files;

    child->files = kmalloc(sizeof(struct vfs_file) * VFS_MAX_OPEN);
    if (!child->files) return -1;
    kmemcpy(child->files, src, sizeof(struct vfs_file) * VFS_MAX_OPEN);

    for (int i = 0; i < VFS_MAX_OPEN; i++) {
        if (child->files[i].in_use &&
            (child->files[i].ops == &pipe_read_ops ||
             child->files[i].ops == &pipe_write_ops))
            pipe_retain(&child->files[i]);
    }
    return 0;
}

/* Release every open fd in the process's table and free the table itself.
   Called when a process is reaped/terminated. */
void vfs_proc_files_release(void *proc) {
    process_t *p = (process_t*)proc;
    if (!p || !p->files) return;
    for (int i = 0; i < VFS_MAX_OPEN; i++) {
        struct vfs_file *f = &p->files[i];
        if (!f->in_use) continue;
        if (f->ops && f->ops->close) f->ops->close(f);
        if (f->ops == &pipe_read_ops || f->ops == &pipe_write_ops)
            pipe_release(f);
        f->in_use = false;
    }
    kfree(p->files);
    p->files = NULL;
}

void vfs_debug_print(int fd) {
    struct vfs_file *file = vfs_get_file(fd);
    if (!file || !file->inode) {
        vga_putln("Invalid FD", ATTR_DEFAULT);
        return;
    }
    
    vga_puts("inode: ", ATTR_DEFAULT);
    vga_put_u64(file->inode->ino, ATTR_DEFAULT);
    vga_puts(", mode: 0x", ATTR_DEFAULT);
    vga_put_u64(file->inode->mode, ATTR_DEFAULT);
    vga_puts(", size: ", ATTR_DEFAULT);
    vga_put_u64(file->inode->size, ATTR_DEFAULT);
    vga_putln("", ATTR_DEFAULT);
    
    if VFS_IS_DIR(file->inode->mode) {
        vga_putln("Directory entries:", ATTR_DEFAULT);
        for (int i = 0; i < file->inode->entry_count; i++) {
            vga_puts("  ", ATTR_DEFAULT);
            vga_puts(file->inode->entries[i].name, ATTR_DEFAULT);
            vga_puts(" -> ino ", ATTR_DEFAULT);
            vga_put_u64(file->inode->entries[i].inode_num, ATTR_DEFAULT);
            vga_putln("", ATTR_DEFAULT);
        }
    }
}
