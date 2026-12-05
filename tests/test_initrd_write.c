/* Regression test for initrd population after VFS write-mode enforcement.
 * It compiles the real initrd parser and provides a tiny VFS model that
 * refuses writes through an O_RDONLY descriptor, just like kernel/fs/vfs.c.
 */
#include <types.h>
#include <string.h>
#include <vfs.h>
#include "../kernel/core/initrd.h"

extern int puts(const char *s);

static u32 g_open_flags = 0xffffffffu;
static u8 g_written[32];
static u32 g_written_size;

int vfs_mkdir(const char *path) { (void)path; return VFS_OK; }
int vfs_touch(const char *path) { (void)path; return VFS_OK; }
int vfs_open(const char *path, u32 flags) {
    if (kstrcmp(path, "/sbin/init") != 0) return VFS_ERR_NOTFOUND;
    g_open_flags = flags;
    return 3;
}
int vfs_write(int fd, const void *buf, size_t size) {
    if (fd != 3) return VFS_ERR_INVAL;
    if ((g_open_flags & 3u) == 0) return VFS_ERR_PERM;
    if (size > sizeof(g_written)) return VFS_ERR_FULL;
    const u8 *src = (const u8 *)buf;
    for (size_t i = 0; i < size; ++i) g_written[i] = src[i];
    g_written_size = (u32)size;
    return (int)size;
}
int vfs_close(int fd) { return fd == 3 ? VFS_OK : VFS_ERR_INVAL; }

static void put_hex8(u8 *out, u32 value) {
    static const char digits[] = "0123456789abcdef";
    for (int i = 7; i >= 0; --i) {
        out[i] = (u8)digits[value & 15u];
        value >>= 4;
    }
}

static void append_cpio(u8 *buf, size_t *off, const char *name,
                        u32 mode, const u8 *data, u32 data_size) {
    u32 fields[13] = { 1, mode, 0, 0, 1, 0, data_size,
                       0, 0, 0, 0, (u32)kstrlen(name) + 1, 0 };
    const char magic[] = "070701";
    for (int i = 0; i < 6; ++i) buf[(*off)++] = (u8)magic[i];
    for (int i = 0; i < 13; ++i) {
        put_hex8(buf + *off, fields[i]);
        *off += 8;
    }
    for (size_t i = 0; name[i]; ++i) buf[(*off)++] = (u8)name[i];
    buf[(*off)++] = 0;
    while (*off & 3u) buf[(*off)++] = 0;
    for (u32 i = 0; i < data_size; ++i) buf[(*off)++] = data[i];
    while (*off & 3u) buf[(*off)++] = 0;
}

/* The real parser is compiled into this test translation unit. */
#include "../kernel/core/initrd.c"

int main(void) {
    u8 archive[512];
    size_t off = 0;
    const u8 payload[] = { 'I', 'N', 'I', 'T', '!' };
    append_cpio(archive, &off, "sbin", 0040755u, NULL, 0);
    append_cpio(archive, &off, "sbin/init", 0100755u, payload, sizeof(payload));
    append_cpio(archive, &off, "TRAILER!!!", 0, NULL, 0);

    int rc = initrd_mount(archive, off);
    if (rc != VFS_OK || g_open_flags != 1u ||
        g_written_size != sizeof(payload)) {
        puts("test_initrd_write: FAIL: initrd payload not written with O_WRONLY");
        return 1;
    }
    for (u32 i = 0; i < sizeof(payload); ++i) {
        if (g_written[i] != payload[i]) {
            puts("test_initrd_write: FAIL: payload mismatch");
            return 1;
        }
    }
    puts("test_initrd_write: PASS");
    return 0;
}
