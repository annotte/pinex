#include "ext2.h"
#include <string.h>
#include <rtc.h>
#include <vga.h>
#include <mm.h>

extern void *malloc(unsigned long size);
extern void free(void *ptr);
extern int open(const char *path, int flags, ...);
extern long read(int fd, void *buffer, unsigned long size);
extern int close(int fd);
extern int printf(const char *format, ...);

static u8 *g_disk;
static u64 g_disk_bytes;

void *kmalloc(usize size) { return malloc((unsigned long)size); }
void kfree(void *ptr) { free(ptr); }
void *krealloc(void *ptr, usize size) { (void)ptr; (void)size; return NULL; }

void rtc_read(rtc_time_t *t) {
    if (!t) return;
    t->year = 2026; t->month = 12; t->day = 2;
    t->hour = 12; t->minute = 0; t->second = 0;
}
u64 rtc_time_to_epoch(const rtc_time_t *t) { (void)t; return 1796212800ULL; }

void vga_puts(const char *s, u8 attr) { (void)s; (void)attr; }
void vga_putln(const char *s, u8 attr) { (void)s; (void)attr; }

static int fake_read(void *priv, u64 sector, u32 count, void *buffer) {
    u8 *disk = (u8*)priv;
    u64 off = sector * 512ULL;
    u64 len = (u64)count * 512ULL;
    if (!disk || !buffer || off > g_disk_bytes || len > g_disk_bytes - off) return -1;
    kmemcpy(buffer, disk + off, (usize)len);
    return 0;
}
static int fake_write(void *priv, u64 sector, u32 count, const void *buffer) {
    u8 *disk = (u8*)priv;
    u64 off = sector * 512ULL;
    u64 len = (u64)count * 512ULL;
    if (!disk || !buffer || off > g_disk_bytes || len > g_disk_bytes - off) return -1;
    kmemcpy(disk + off, buffer, (usize)len);
    return 0;
}
static block_dev_ops_t fake_ops = { .read = fake_read, .write = fake_write };
int block_read(struct block_device *dev, u64 sector, u32 count, void *buffer) {
    if (!dev || !dev->ops || !dev->ops->read) return -1;
    return dev->ops->read(dev->private, sector, count, buffer);
}
int block_write(struct block_device *dev, u64 sector, u32 count, const void *buffer) {
    if (!dev || !dev->ops || !dev->ops->write || (dev->flags & BLOCK_FLAG_READONLY)) return -1;
    return dev->ops->write(dev->private, sector, count, buffer);
}
int block_ioctl(struct block_device *dev, int cmd, void *arg) {
    (void)dev; (void)cmd; (void)arg; return 0;
}

static int fail(const char *what) {
    printf("FAIL: %s\n", what);
    return 1;
}

static int load_image(const char *path) {
    int fd = open(path, 0);
    if (fd < 0) return -1;
    g_disk_bytes = 32ULL * 1024ULL * 1024ULL;
    g_disk = (u8*)malloc((unsigned long)g_disk_bytes);
    if (!g_disk) { close(fd); return -1; }
    u64 done = 0;
    while (done < g_disk_bytes) {
        long n = read(fd, g_disk + done, (unsigned long)(g_disk_bytes - done));
        if (n <= 0) { close(fd); return -1; }
        done += (u64)n;
    }
    close(fd);
    return 0;
}

static int entry_exists(struct vfs_inode *dir, const char *name, u32 *ino) {
    for (int i = 0; i < dir->entry_count && i < 64; ++i) {
        if (kstrcmp(dir->entries[i].name, name) == 0) {
            if (ino) *ino = dir->entries[i].inode_num;
            return 1;
        }
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 2 || load_image(argv[1]) != 0) return fail("load generated Pinex image");

    struct block_device dev;
    kmemset(&dev, 0, sizeof(dev));
    kstrcpy(dev.name, "testdisk");
    dev.sector_count = g_disk_bytes / 512;
    dev.sector_size = 512;
    dev.private = g_disk;
    dev.ops = &fake_ops;
    dev.in_use = true;

    struct vfs_mount mount;
    kmemset(&mount, 0, sizeof(mount));
    mount.block_dev = &dev;
    if (ext2_fs_ops.mount(&mount) != VFS_OK) return fail("mount Pinex filesystem");
    if (mount.read_only) return fail("Pinex signature should enable read-write mount");

    struct vfs_inode *root = NULL;
    if (ext2_fs_ops.root(&mount, &root) != VFS_OK || !root) return fail("load root inode");

    const u32 file_mode = VFS_TYPE_REG | VFS_PERM_RWX_U | VFS_PERM_GR | VFS_PERM_OR;
    const u32 dir_mode = VFS_TYPE_DIR | VFS_PERM_RWX_U | VFS_PERM_GR | VFS_PERM_OR |
                         VFS_PERM_GX | VFS_PERM_OX;
    struct vfs_inode *file = NULL;
    if (ext2_fs_ops.create(root, "persist.bin", file_mode, &file) != VFS_OK || !file)
        return fail("create persistent file");

    static u8 payload[16000];
    static u8 verify[16000];
    for (u32 i = 0; i < sizeof(payload); ++i) payload[i] = (u8)((i * 37u + 11u) & 0xFFu);
    if (!file->ops || !file->ops->write || !file->ops->read) return fail("regular inode ops");
    if (file->ops->write(file, payload, sizeof(payload), 0) != (int)sizeof(payload))
        return fail("write data including single-indirect blocks");
    kmemset(verify, 0, sizeof(verify));
    if (file->ops->read(file, verify, sizeof(verify), 0) != (int)sizeof(verify) ||
        kmemcmp(payload, verify, sizeof(payload)) != 0)
        return fail("read back multi-block file");

    if (ext2_fs_ops.truncate(file) != VFS_OK || file->size != 0)
        return fail("truncate and free data blocks");
    static const char small[] = "Pinex persistent storage survives remount.\n";
    if (file->ops->write(file, small, sizeof(small) - 1, 0) != (int)(sizeof(small) - 1))
        return fail("write after truncate");

    struct vfs_inode *dir = NULL;
    if (ext2_fs_ops.mkdir(root, "persist-dir", dir_mode, &dir) != VFS_OK || !dir)
        return fail("mkdir on disk");
    struct vfs_inode *nested = NULL;
    if (ext2_fs_ops.create(dir, "child.txt", file_mode, &nested) != VFS_OK || !nested)
        return fail("create file in new directory");
    if (nested->ops->write(nested, small, sizeof(small) - 1, 0) != (int)(sizeof(small) - 1))
        return fail("write nested file");

    struct vfs_inode *gone = NULL;
    if (ext2_fs_ops.create(root, "gone.bin", file_mode, &gone) != VFS_OK || !gone)
        return fail("create file for unlink test");
    if (ext2_fs_ops.unlink(root, "gone.bin", gone) != VFS_OK)
        return fail("unlink persistent file");
    if (ext2_fs_ops.unlink(root, "persist-dir", dir) != VFS_ERR_EXISTS)
        return fail("refuse to remove non-empty directory");
    struct vfs_inode *empty_dir = NULL;
    if (ext2_fs_ops.mkdir(root, "empty-dir", dir_mode, &empty_dir) != VFS_OK || !empty_dir ||
        ext2_fs_ops.unlink(root, "empty-dir", empty_dir) != VFS_OK)
        return fail("create and remove empty directory");

    ext2_fs_ops.unmount(&mount);

    /* A fresh mount must discover names and data from disk, not cached inodes. */
    kmemset(&mount, 0, sizeof(mount));
    mount.block_dev = &dev;
    if (ext2_fs_ops.mount(&mount) != VFS_OK || mount.read_only)
        return fail("remount Pinex filesystem read-write");
    root = NULL;
    if (ext2_fs_ops.root(&mount, &root) != VFS_OK || !root) return fail("reload root inode");
    u32 file_ino = 0, dir_ino = 0;
    if (!entry_exists(root, "persist.bin", &file_ino) ||
        !entry_exists(root, "persist-dir", &dir_ino) ||
        entry_exists(root, "gone.bin", NULL) || entry_exists(root, "empty-dir", NULL))
        return fail("directory entries survive remount and unlink");
    file = NULL;
    if (ext2_fs_ops.load_inode(&mount, file_ino, &file) != VFS_OK || !file)
        return fail("reload persisted file inode");
    kmemset(verify, 0, sizeof(verify));
    if (file->size != sizeof(small) - 1 ||
        file->ops->read(file, verify, sizeof(verify), 0) != (int)(sizeof(small) - 1) ||
        kmemcmp(verify, small, sizeof(small) - 1) != 0)
        return fail("file contents survive remount");

    struct vfs_inode *dir2 = NULL;
    if (ext2_fs_ops.load_inode(&mount, dir_ino, &dir2) != VFS_OK || !dir2)
        return fail("reload persisted directory");
    u32 child_ino = 0;
    if (!entry_exists(dir2, "child.txt", &child_ino)) return fail("nested entry survives remount");

    ext2_fs_ops.unmount(&mount);

    /* The custom directory format is unsafe to write as generic ext2. */
    g_disk[1024 + 104] = 'X';
    kmemset(&mount, 0, sizeof(mount));
    mount.block_dev = &dev;
    if (ext2_fs_ops.mount(&mount) != VFS_OK || !mount.read_only)
        return fail("unknown ext2 volume must stay read-only");
    root = NULL;
    if (ext2_fs_ops.root(&mount, &root) != VFS_OK || !root) return fail("read-only root load");
    file = NULL;
    if (ext2_fs_ops.create(root, "must-not-write", file_mode, &file) != VFS_ERR_READONLY)
        return fail("refuse writes to unknown ext2 format");
    ext2_fs_ops.unmount(&mount);

    g_disk[1024 + 104] = 'P';
    /* Corrupting a reserved metadata bit must downgrade the mount to RO. */
    g_disk[3 * 1024 + (5 >> 3)] &= (u8)~(1u << (5 & 7));
    kmemset(&mount, 0, sizeof(mount));
    mount.block_dev = &dev;
    if (ext2_fs_ops.mount(&mount) != VFS_OK || !mount.read_only)
        return fail("reserved inode-table blocks must remain allocated");
    ext2_fs_ops.unmount(&mount);
    g_disk[3 * 1024 + (5 >> 3)] |= (u8)(1u << (5 & 7));

    dev.flags = BLOCK_FLAG_READONLY;
    kmemset(&mount, 0, sizeof(mount));
    mount.block_dev = &dev;
    if (ext2_fs_ops.mount(&mount) != VFS_OK || !mount.read_only)
        return fail("read-only physical device must remain read-only");
    ext2_fs_ops.unmount(&mount);

    printf("ext2 writable regression: PASS (create, indirect write, truncate, mkdir, unlink, remount persistence, read-only guards)\n");
    free(g_disk);
    return 0;
}
