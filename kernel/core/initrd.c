#include "initrd.h"
#include <vfs.h>
#include <string.h>
#include <types.h>

#define CPIO_HDR_SIZE 110
#define CPIO_MAX_NAME 1024
#define CPIO_MAGIC "070701"

static u32 rd_hex8(const char *p) {
    u32 v = 0;
    for (int i = 0; i < 8; i++) {
        char c = p[i];
        u32 d;
        if (c >= '0' && c <= '9') d = (u32)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (u32)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (u32)(c - 'A' + 10);
        else return 0;
        v = (v << 4) | d;
    }
    return v;
}

static u64 align4(u64 x) { return (x + 3ULL) & ~3ULL; }

static int valid_component_path(const char *p) {
    if (!p || p[0] != '/') return 0;
    for (size_t i = 1; p[i]; i++) {
        if (p[i] == '.' && p[i + 1] == '.' &&
            (i == 1 || p[i - 1] == '/') &&
            (p[i + 2] == '\0' || p[i + 2] == '/')) return 0;
    }
    return 1;
}

static int mkdir_parents(const char *path) {
    char tmp[VFS_MAX_PATH];
    size_t n = kstrlen(path);
    if (n == 0 || n >= sizeof(tmp)) return VFS_ERR_INVAL;
    kstrcpy(tmp, path);
    for (size_t i = 1; i < n; i++) {
        if (tmp[i] != '/') continue;
        tmp[i] = '\0';
        if (tmp[0]) {
            int rc = vfs_mkdir(tmp);
            if (rc != VFS_OK && rc != VFS_ERR_EXISTS) return rc;
        }
        tmp[i] = '/';
    }
    return VFS_OK;
}

int initrd_mount(const void *image, u64 size) {
    if (!image || size < CPIO_HDR_SIZE) return VFS_ERR_INVAL;
    const u8 *base = (const u8 *)image;
    u64 off = 0;
    int files = 0;

    while (off + CPIO_HDR_SIZE <= size) {
        const char *h = (const char *)(base + off);
        if (kstrncmp(h, CPIO_MAGIC, 6) != 0) return VFS_ERR_IO;

        u32 mode = rd_hex8(h + 14);
        u32 fsize = rd_hex8(h + 54);
        u32 namesz = rd_hex8(h + 94);
        if (namesz == 0 || namesz >= CPIO_MAX_NAME) return VFS_ERR_IO;

        u64 name_off = off + CPIO_HDR_SIZE;
        u64 data_off = align4(name_off + namesz);
        u64 next = align4(data_off + fsize);
        if (data_off > size || next > size) return VFS_ERR_IO;

        char name[CPIO_MAX_NAME];
        kstrncpy(name, (const char *)(base + name_off), sizeof(name) - 1);
        name[sizeof(name) - 1] = '\0';
        if (name[0] == '.' && name[1] == '/') {
            size_t j = 0;
            while (name[j + 2] && j + 1 < sizeof(name)) {
                name[j] = name[j + 2];
                j++;
            }
            name[j] = '\0';
        }
        if (kstrcmp(name, "TRAILER!!!") == 0) break;
        if (name[0] != '/') {
            char abs[VFS_MAX_PATH];
            if (kstrlen(name) + 2 >= sizeof(abs)) return VFS_ERR_INVAL;
            abs[0] = '/';
            kstrcpy(abs + 1, name);
            kstrcpy(name, abs);
        }
        if (!valid_component_path(name) || kstrlen(name) >= VFS_MAX_PATH)
            return VFS_ERR_INVAL;

        int is_dir = ((mode & 0170000U) == 0040000U);
        if (is_dir) {
            int rc = vfs_mkdir(name);
            if (rc != VFS_OK && rc != VFS_ERR_EXISTS) return rc;
        } else if ((mode & 0170000U) == 0100000U || (mode & 0170000U) == 0120000U) {
            int rc = mkdir_parents(name);
            if (rc != VFS_OK) return rc;
            rc = vfs_touch(name);
            if (rc != VFS_OK && rc != VFS_ERR_EXISTS) return rc;
            /* The VFS now enforces the access mode passed to vfs_open().
               Initrd population writes the archive payload into the fresh
               in-memory inode, so this descriptor must be O_WRONLY (1), not
               O_RDONLY (0). */
            int fd = vfs_open(name, 1);
            if (fd < 0) return fd;
            if (fsize > VFS_MAX_FILE_SIZE) {
                vfs_close(fd);
                return VFS_ERR_FULL;
            }
            if (fsize) {
                int wr = vfs_write(fd, base + data_off, fsize);
                if (wr < 0 || (u32)wr != fsize) {
                    vfs_close(fd);
                    return VFS_ERR_IO;
                }
            }
            vfs_close(fd);
            files++;
        }

        off = next;
    }

    return files > 0 ? VFS_OK : VFS_ERR_INVAL;
}
