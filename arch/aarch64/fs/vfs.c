

#include "vfs.h"
#include "../include/string.h"
#include "../include/mm.h"
#include "../drivers/video/vga.h"

static struct vfs_file open_files[VFS_MAX_OPEN];
static struct vfs_mount mounts[VFS_MAX_MOUNTS];
static struct vfs_inode root_inode;

#define MAX_INODES 256
#define MAX_DIR_ENTRIES 64

typedef struct {
    char name[64];
    size_t inode_num;
} dir_entry_t;

typedef struct {
    u32 ino;
    u32 mode;
    u32 size;
    u32 parent;
    dir_entry_t entries[MAX_DIR_ENTRIES];
    int entry_count;
    char *file_data;
    size_t file_capacity;
} mem_inode_t;

static mem_inode_t inodes[MAX_INODES];
static u32 next_inode = 0;

static mem_inode_t* get_inode(u32 ino) {
    if (ino >= MAX_INODES) return NULL;
    if (ino > 0 && inodes[ino].ino == 0) return NULL;
    return &inodes[ino];
}

static mem_inode_t* create_inode(u32 mode, u32 parent) {
    if (next_inode >= MAX_INODES) return NULL;

    mem_inode_t *inode = &inodes[next_inode];
    kmemset(inode, 0, sizeof(mem_inode_t));
    inode->ino = next_inode;
    inode->mode = mode;
    inode->parent = parent;
    inode->entry_count = 0;
    inode->file_capacity = 256;
    inode->file_data = kmalloc(256);
    if (!inode->file_data) {
        inode->file_capacity = 0;
    } else {
        inode->file_data[0] = '\0';
    }

    if (mode & VFS_TYPE_DIR) {
        kstrcpy(inode->entries[0].name, ".");
        inode->entries[0].inode_num = next_inode;
        kstrcpy(inode->entries[1].name, "..");
        inode->entries[1].inode_num = parent;
        inode->entry_count = 2;
        if (inode->file_data) {
            kfree(inode->file_data);
            inode->file_data = NULL;
            inode->file_capacity = 0;
        }
    }

    next_inode++;
    return inode;
}

static dir_entry_t* find_entry(mem_inode_t *dir, const char *name) {
    if (!(dir->mode & VFS_TYPE_DIR)) return NULL;

    for (int i = 0; i < dir->entry_count; i++) {
        if (kstrcmp(dir->entries[i].name, name) == 0) {
            return &dir->entries[i];
        }
    }
    return NULL;
}

static int add_entry(mem_inode_t *dir, const char *name, u32 inode_num) {
    if (!(dir->mode & VFS_TYPE_DIR)) return -1;
    if (dir->entry_count >= MAX_DIR_ENTRIES) return -1;

    if (find_entry(dir, name)) return -1;

    kstrcpy(dir->entries[dir->entry_count].name, name);
    dir->entries[dir->entry_count].inode_num = inode_num;
    dir->entry_count++;
    return 0;
}

int vfs_init(void) {
    kmemset(open_files, 0, sizeof(open_files));
    kmemset(mounts, 0, sizeof(mounts));
    kmemset(inodes, 0, sizeof(inodes));

    mem_inode_t *root = create_inode(VFS_TYPE_DIR | VFS_PERM_R | VFS_PERM_W | VFS_PERM_X, 0);
    root->entries[1].inode_num = 0;

    root_inode.ino = 0;
    root_inode.size = 0;
    root_inode.mode = VFS_TYPE_DIR | VFS_PERM_R | VFS_PERM_W | VFS_PERM_X;
    root_inode.uid = 0;
    root_inode.gid = 0;
    root_inode.atime = 0;
    root_inode.mtime = 0;
    root_inode.ctime = 0;
    root_inode.data = root;
    root_inode.mount = NULL;
    root_inode.ops = NULL;

    mem_inode_t *home = create_inode(VFS_TYPE_DIR | VFS_PERM_R | VFS_PERM_W | VFS_PERM_X, root->ino);
    add_entry(root, "home", home->ino);

    mem_inode_t *live = create_inode(VFS_TYPE_DIR | VFS_PERM_R | VFS_PERM_W | VFS_PERM_X, home->ino);
    add_entry(home, "live", live->ino);

    const char* dirs[] = {"boot", "etc", "var", "tmp", "proc", "dev", "docs", "pine"};
    mem_inode_t *dir_inodes[8];
    for (int i = 0; i < 8; i++) {
        dir_inodes[i] = create_inode(VFS_TYPE_DIR | VFS_PERM_R | VFS_PERM_W | VFS_PERM_X, root->ino);
        add_entry(root, dirs[i], dir_inodes[i]->ino);
    }

    for (int i = 0; i < 6; i++) {
        char tty_name[8];
        tty_name[0] = 't';
        tty_name[1] = 't';
        tty_name[2] = 'y';
        tty_name[3] = '0' + i;
        tty_name[4] = '\0';
        mem_inode_t *tty_dev = create_inode(VFS_TYPE_CHR | VFS_PERM_R | VFS_PERM_W, dir_inodes[5]->ino);
        add_entry(dir_inodes[5], tty_name, tty_dev->ino);
    }

    mem_inode_t *pine_examples = create_inode(VFS_TYPE_DIR | VFS_PERM_R | VFS_PERM_W | VFS_PERM_X, dir_inodes[7]->ino);
    add_entry(dir_inodes[7], "examples", pine_examples->ino);

    mem_inode_t *docs_inode = dir_inodes[6];

    mem_inode_t *pine_lang = create_inode(VFS_TYPE_REG | VFS_PERM_R, docs_inode->ino);
    const char* pine_lang_content =
        "Pine Programming Language\n"
        "=========================\n\n"
        "A compiled language for x86_64.\n\n"
        "QUICK START:\n"
        "1. nano program.pi\n"
        "2. Write code: print(\"Hello!\");\n"
        "3. Ctrl+S (save), Ctrl+X (exit)\n"
        "4. pine program.pi program\n"
        "5. chmod +x program && ./program\n\n"
        "SYNTAX:\n"
        "  let x: int = 10;\n"
        "  if (x > 5) { print(x); }\n"
        "  for i in 0..10 { print(i); }\n\n"
        "TYPES: int, float, string, bool, void\n"
        "OPERATORS: + - * / % == != > < >= <=\n";
    pine_lang->file_data = kmalloc(kstrlen(pine_lang_content) + 1);
    if (pine_lang->file_data) {
        kstrcpy(pine_lang->file_data, pine_lang_content);
        pine_lang->size = kstrlen(pine_lang_content);
        pine_lang->file_capacity = kstrlen(pine_lang_content) + 1;
    }
    add_entry(docs_inode, "pine-lang.txt", pine_lang->ino);

    mem_inode_t *pine_quick = create_inode(VFS_TYPE_REG | VFS_PERM_R, docs_inode->ino);
    const char* pine_quick_content =
        "Pine - Quick Start Guide\n"
        "========================\n\n"
        "STEP 1: Open editor\n"
        "  nano hello.pi\n\n"
        "STEP 2: Write code\n"
        "  print(\"Hello, World!\");\n\n"
        "STEP 3: Save (Ctrl+S) and exit (Ctrl+X)\n\n"
        "STEP 4: Compile\n"
        "  pine hello.pi hello\n\n"
        "STEP 5: Run\n"
        "  chmod +x hello\n"
        "  ./hello\n\n"
        "NANO COMMANDS:\n"
        "  Ctrl+S - Save\n"
        "  Ctrl+X - Exit\n"
        "  Ctrl+G - Help\n"
        "  Arrows - Navigate\n";
    pine_quick->file_data = kmalloc(kstrlen(pine_quick_content) + 1);
    if (pine_quick->file_data) {
        kstrcpy(pine_quick->file_data, pine_quick_content);
        pine_quick->size = kstrlen(pine_quick_content);
        pine_quick->file_capacity = kstrlen(pine_quick_content) + 1;
    }
    add_entry(docs_inode, "pine-quick.txt", pine_quick->ino);

    mounts[0].in_use = true;
    kstrcpy(mounts[0].path, "/");
    mounts[0].root = &root_inode;
    mounts[0].fs_ops = NULL;
    mounts[0].data = NULL;

    vga_putln("[VFS] Initialized", ATTR_OK);
    vga_putln("[VFS] Root filesystem mounted at /", ATTR_INFO);
    vga_putln("[VFS] Created: /home/live, /boot, /etc, /var, /tmp, /proc, /dev, /docs, /pine", ATTR_INFO);
    return VFS_OK;
}

struct vfs_file *vfs_get_file(int fd) {
    if (fd < 0 || fd >= VFS_MAX_OPEN) {
        return NULL;
    }
    if (!open_files[fd].in_use) {
        return NULL;
    }
    return &open_files[fd];
}

struct vfs_mount *vfs_find_mount(const char *path) {
    if (path[0] == '/') {
        return &mounts[0];
    }
    return NULL;
}

static mem_inode_t* resolve_path(const char *path) {
    if (!path) return NULL;

    mem_inode_t *current = get_inode(0); 
    if (!current) return NULL;

    if (kstrcmp(path, "/") == 0 || kstrcmp(path, "") == 0) return current;

    char temp[256];
    kstrncpy(temp, path, sizeof(temp) - 1);
    temp[sizeof(temp) - 1] = '\0';

    char *p = temp;
    if (p[0] == '/') p++;

    while (*p) {
        char *next = p;
        while (*next && *next != '/') next++;
        char saved = *next;
        *next = '\0';

        if (kstrcmp(p, ".") == 0) {
            if (saved) { p = next + 1; continue; }
            return current;
        }
        if (kstrcmp(p, "..") == 0) {
            if (current->parent != current->ino) {
                current = get_inode(current->parent);
            }
            if (saved) { p = next + 1; continue; }
            return current;
        }

        dir_entry_t *entry = find_entry(current, p);
        if (!entry) return NULL;

        current = get_inode(entry->inode_num);
        if (!current) return NULL;

        if (!saved) return current;
        p = next + 1;
    }

    return current;
}

int vfs_open(const char *path, u32 flags) {
    if (!path) return VFS_ERR_INVAL;

    int fd = -1;
    for (int i = 0; i < VFS_MAX_OPEN; i++) {
        if (!open_files[i].in_use) {
            fd = i;
            break;
        }
    }

    if (fd < 0) {
        return VFS_ERR_FULL;
    }

    mem_inode_t *inode = resolve_path(path);
    if (!inode) {
        if (flags & 0x01) {
            open_files[fd].in_use = true;
            kstrncpy(open_files[fd].name, path, VFS_MAX_NAME - 1);
            open_files[fd].name[VFS_MAX_NAME - 1] = '\0';
            open_files[fd].pos = 0;
            open_files[fd].flags = flags;
            open_files[fd].inode = NULL;
            open_files[fd].ops = NULL;
            open_files[fd].data = NULL;
            return fd;
        }
        return VFS_ERR_NOTFOUND;
    }

    open_files[fd].in_use = true;
    kstrncpy(open_files[fd].name, path, VFS_MAX_NAME - 1);
    open_files[fd].name[VFS_MAX_NAME - 1] = '\0';
    open_files[fd].pos = 0;
    open_files[fd].flags = flags;
    open_files[fd].inode = (struct vfs_inode*)inode;
    open_files[fd].ops = NULL;
    open_files[fd].data = NULL;
    return fd;
}

int vfs_close(int fd) {
    struct vfs_file *file = vfs_get_file(fd);
    if (!file) {
        return VFS_ERR_INVAL;
    }

    if (file->ops && file->ops->close) {
        file->ops->close(file);
    }

    file->in_use = false;
    return VFS_OK;
}

int vfs_read(int fd, void *buf, size_t size) {
    struct vfs_file *file = vfs_get_file(fd);
    if (!file) {
        return VFS_ERR_INVAL;
    }

    if (file->inode && (file->inode->mode & VFS_TYPE_DIR)) {
        return VFS_ERR_ISDIR;
    }

    if (file->ops && file->ops->read) {
        return file->ops->read(file, buf, size);
    }

    if (file->inode && file->inode->file_data) {
        size_t remaining = file->inode->size - file->pos;
        size_t to_read = size < remaining ? size : remaining;

        if (to_read > 0) {
            kmemcpy(buf, file->inode->file_data + file->pos, to_read);
            file->pos += to_read;
            return (int)to_read;
        }
        return 0;
    }

    return VFS_ERR_IO;
}

int vfs_write(int fd, const void *buf, size_t size) {
    struct vfs_file *file = vfs_get_file(fd);
    if (!file) {
        return VFS_ERR_INVAL;
    }

    if (file->inode && (file->inode->mode & VFS_TYPE_DIR)) {
        return VFS_ERR_ISDIR;
    }

    if (file->ops && file->ops->write) {
        return file->ops->write(file, buf, size);
    }

    if (!file->inode) {

        char parent_path[256];
        kstrncpy(parent_path, file->name, sizeof(parent_path) - 1);
        parent_path[sizeof(parent_path) - 1] = '\0';

        char *last_slash = NULL;
        for (char *p = parent_path; *p; p++) {
            if (*p == '/') last_slash = p;
        }

        mem_inode_t *parent;
        const char *name;

        if (!last_slash || last_slash == parent_path) {
            parent = get_inode(0);
            name = file->name;
            if (name[0] == '/') name++;
        } else {
            *last_slash = '\0';
            parent = resolve_path(parent_path);
            name = last_slash + 1;
        }

        if (!parent || !(parent->mode & VFS_TYPE_DIR)) {
            return VFS_ERR_NOTDIR;
        }

        mem_inode_t *new_file = create_inode(VFS_TYPE_REG | VFS_PERM_R | VFS_PERM_W, parent->ino);
        if (!new_file) return VFS_ERR_NOMEM;
        if (add_entry(parent, name, new_file->ino) < 0) {
            return VFS_ERR_EXISTS;
        }

        file->inode = (struct vfs_inode*)new_file;
    }

    mem_inode_t *inode = (mem_inode_t*)file->inode;
    if (!inode) return VFS_ERR_IO;
    size_t new_pos = file->pos + size;
    size_t required_capacity = new_pos + 1;
    if (required_capacity > inode->file_capacity) {
        size_t new_capacity = required_capacity * 2;
        char *new_data = kmalloc(new_capacity);
        if (!new_data) return VFS_ERR_NOMEM;
        if (inode->file_data && inode->size > 0) {
            kmemcpy(new_data, inode->file_data, inode->size);
        }
        inode->file_data = new_data;
        inode->file_capacity = new_capacity;
    }
    kmemcpy(inode->file_data + file->pos, buf, size);
    file->pos = new_pos;
    if (file->pos > inode->size) {
        inode->size = file->pos;
    }
    inode->file_data[inode->size] = '\0';

    return (int)size;
}

void vfs_debug_print(int fd) {
    struct vfs_file *file = vfs_get_file(fd);
    if (!file || !file->inode) return;
    mem_inode_t *inode = (mem_inode_t*)file->inode;
    vga_puts("File size: ", ATTR_INFO);
    vga_put_u64(inode->size, ATTR_INFO);
    vga_putln("", ATTR_DEFAULT);
    vga_puts("File data: '", ATTR_INFO);
    vga_puts(inode->file_data, ATTR_INFO);
    vga_putln("'", ATTR_INFO);
}

int vfs_seek(int fd, size_t offset, int whence) {
    struct vfs_file *file = vfs_get_file(fd);
    if (!file) {
        return VFS_ERR_INVAL;
    }

    if (file->ops && file->ops->seek) {
        return file->ops->seek(file, offset, whence);
    }

    switch (whence) {
        case VFS_SEEK_SET:
            file->pos = offset;
            break;
        case VFS_SEEK_CUR:
            file->pos += offset;
            break;
        case VFS_SEEK_END:
            if (file->inode) {
                file->pos = file->inode->size - offset;
            } else {
                file->pos = offset;
            }
            break;
        default:
            return VFS_ERR_INVAL;
    }

    return file->pos;
}

int vfs_truncate(int fd) {
    struct vfs_file *file = vfs_get_file(fd);
    if (!file) {
        return VFS_ERR_INVAL;
    }
    
    if (!file->inode) {
        return VFS_ERR_INVAL;
    }
    
    file->pos = 0;
    file->inode->size = 0;
    if (file->inode->file_data) {
        file->inode->file_data[0] = '\0';
    }
    
    return VFS_OK;
}

int vfs_opendir(const char *path) {
    return vfs_open(path, 0);
}

int vfs_readdir(int fd, char *name, size_t *ino) {
    struct vfs_file *file = vfs_get_file(fd);
    if (!file) {
        return VFS_ERR_INVAL;
    }

    mem_inode_t *dir = (mem_inode_t*)file->inode;
    if (!dir || !(dir->mode & VFS_TYPE_DIR)) {
        return VFS_ERR_NOTDIR;
    }

    if (file->pos >= (size_t)dir->entry_count) {
        return VFS_ERR_NOTFOUND;
    }

    kstrcpy(name, dir->entries[file->pos].name);
    *ino = dir->entries[file->pos].inode_num;
    file->pos++;
    return VFS_OK;
}

int vfs_closedir(int fd) {
    return vfs_close(fd);
}

int vfs_mkdir(const char *path) {
    if (!path) return VFS_ERR_INVAL;

    char parent_path[256];
    kstrncpy(parent_path, path, sizeof(parent_path) - 1);
    parent_path[sizeof(parent_path) - 1] = '\0';

    char *last_slash = NULL;
    for (char *p = parent_path; *p; p++) {
        if (*p == '/') last_slash = p;
    }

    mem_inode_t *parent;
    const char *name;

    if (!last_slash || last_slash == parent_path) {
        parent = get_inode(0);
        name = path;
        if (name[0] == '/') name++;
    } else {
        *last_slash = '\0';
        parent = resolve_path(parent_path);
        name = last_slash + 1;
    }

    if (!parent) return VFS_ERR_NOTFOUND;
    if (!(parent->mode & VFS_TYPE_DIR)) return VFS_ERR_NOTDIR;
    if (find_entry(parent, name)) return VFS_ERR_EXISTS;
    mem_inode_t *new_dir = create_inode(VFS_TYPE_DIR | VFS_PERM_R | VFS_PERM_W | VFS_PERM_X, parent->ino);
    if (!new_dir) return VFS_ERR_NOMEM;
    if (add_entry(parent, name, new_dir->ino) < 0) {
        return VFS_ERR_EXISTS;
    }

    return VFS_OK;
}

int vfs_touch(const char *path) {
    if (!path) return VFS_ERR_INVAL;

    char parent_path[256];
    kstrncpy(parent_path, path, sizeof(parent_path) - 1);
    parent_path[sizeof(parent_path) - 1] = '\0';

    char *last_slash = NULL;
    for (char *p = parent_path; *p; p++) {
        if (*p == '/') last_slash = p;
    }

    mem_inode_t *parent;
    const char *name;

    if (!last_slash || last_slash == parent_path) { 
        parent = get_inode(0);
        name = path;
        if (name[0] == '/') name++;
    } else {
        *last_slash = '\0';
        parent = resolve_path(parent_path);
        name = last_slash + 1;
    }

    if (!parent) return VFS_ERR_NOTFOUND;
    if (!(parent->mode & VFS_TYPE_DIR)) return VFS_ERR_NOTDIR;
    dir_entry_t *existing = find_entry(parent, name);
    if (existing) {
        return VFS_OK;
    }

    mem_inode_t *new_file = create_inode(VFS_TYPE_REG | VFS_PERM_R | VFS_PERM_W, parent->ino);
    if (!new_file) return VFS_ERR_NOMEM;

    if (add_entry(parent, name, new_file->ino) < 0) {
        return VFS_ERR_EXISTS;
    }

    return VFS_OK;
}

int vfs_stat(const char *path, struct vfs_inode *stat) {
    if (!stat) {
        return VFS_ERR_INVAL;
    }

    int fd = vfs_open(path, 0);
    if (fd < 0) {
        return fd;
    }

    struct vfs_file *file = vfs_get_file(fd);
    if (file && file->inode) {
        kmemcpy(stat, file->inode, sizeof(struct vfs_inode));
    }

    vfs_close(fd);
    return VFS_OK;
}

int vfs_unlink(const char *path) {

    (void)path;
    return VFS_ERR_IO;
}

int vfs_mount_fs(const char *device, const char *path, struct vfs_fs_ops *fs_ops) {

    struct vfs_mount *mount = NULL;
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (!mounts[i].in_use) {
            mount = &mounts[i];
            break;
        }
    }

    if (!mount) {
        return VFS_ERR_FULL;
    }

    kstrncpy(mount->path, path, VFS_MAX_PATH - 1);
    mount->path[VFS_MAX_PATH - 1] = '\0';
    mount->fs_ops = fs_ops;
    mount->data = NULL;
    mount->in_use = true;

    if (fs_ops && fs_ops->mount) {
        int ret = fs_ops->mount(mount);
        if (ret != VFS_OK) {
            mount->in_use = false;
            return ret;
        }
    }

    vga_putln("[VFS] Mounted filesystem at ", ATTR_INFO);
    vga_putln(path, ATTR_INFO);

    return VFS_OK;
}

int vfs_unmount(const char *path) {
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (mounts[i].in_use && kstrcmp(mounts[i].path, path) == 0) {
            if (mounts[i].fs_ops && mounts[i].fs_ops->unmount) {
                mounts[i].fs_ops->unmount(&mounts[i]);
            }
            mounts[i].in_use = false;
            return VFS_OK;
        }
    }

    return VFS_ERR_NOTFOUND;
}
