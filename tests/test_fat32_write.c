#include <stdio.h>
#include <stdlib.h>
#include "/usr/include/string.h"
#include <stdint.h>
#include <block.h>
#include <fat32.h>
#include <mm.h>

#define TEST_SECTORS 66581u
#define TEST_RESERVED 32u
#define TEST_FAT_SECTORS 512u
#define TEST_DATA_LBA (TEST_RESERVED + 2u * TEST_FAT_SECTORS)
#define TEST_CLUSTERS (TEST_SECTORS - TEST_DATA_LBA)

static u8 *disk_image;

void *kmalloc(usize size) { return malloc((size_t)size); }
void kfree(void *ptr) { free(ptr); }
void vga_puts(const char *s, u8 attr) { (void)s; (void)attr; }
void vga_putln(const char *s, u8 attr) { (void)s; (void)attr; }

static int mem_read(void *priv, u64 sector, u32 count, void *buffer) {
    u8 *image = (u8*)priv;
    if (!image || !buffer || sector + count > TEST_SECTORS) return -1;
    memcpy(buffer, image + (size_t)sector * 512u, (size_t)count * 512u);
    return 0;
}

static int mem_write(void *priv, u64 sector, u32 count, const void *buffer) {
    u8 *image = (u8*)priv;
    if (!image || !buffer || sector + count > TEST_SECTORS) return -1;
    memcpy(image + (size_t)sector * 512u, buffer, (size_t)count * 512u);
    return 0;
}

static int mem_ioctl(void *priv, int cmd, void *arg) {
    (void)priv; (void)arg;
    return cmd == BLOCK_IOCTL_FLUSH ? 0 : -1;
}

int block_read(struct block_device *dev, u64 sector, u32 count, void *buffer) {
    if (!dev || !dev->ops || !dev->ops->read) return -1;
    return dev->ops->read(dev->private, sector, count, buffer);
}

int block_write(struct block_device *dev, u64 sector, u32 count, const void *buffer) {
    if (!dev || !dev->ops || !dev->ops->write) return -1;
    return dev->ops->write(dev->private, sector, count, buffer);
}

int block_ioctl(struct block_device *dev, int cmd, void *arg) {
    if (!dev || !dev->ops || !dev->ops->ioctl) return -1;
    return dev->ops->ioctl(dev->private, cmd, arg);
}

static void put16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void put32(u8 *p, u32 v) {
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}

static int fail(const char *what) {
    fprintf(stderr, "FAT32 host test FAILED: %s\n", what);
    return 1;
}

static void format_test_fat32(void) {
    u8 *boot = disk_image;
    boot[0] = 0xEB; boot[1] = 0x58; boot[2] = 0x90;
    memcpy(boot + 3, "PINEXFAT", 8);
    put16(boot + 11, 512);
    boot[13] = 1;
    put16(boot + 14, TEST_RESERVED);
    boot[16] = 2;
    put16(boot + 17, 0);
    put16(boot + 19, 0);
    boot[21] = 0xF8;
    put16(boot + 22, 0);
    put32(boot + 32, TEST_SECTORS);
    put32(boot + 36, TEST_FAT_SECTORS);
    put16(boot + 40, 0);
    put32(boot + 44, 2);
    put16(boot + 48, 1);
    put16(boot + 50, 6);
    boot[64] = 0x80;
    boot[66] = 0x29;
    put32(boot + 67, 0x50494E45u);
    memcpy(boot + 71, "PINEX TEST ", 11);
    memcpy(boot + 82, "FAT32   ", 8);
    boot[510] = 0x55; boot[511] = 0xAA;

    /* Both FAT copies: reserved entries and the root directory cluster. */
    for (u32 copy = 0; copy < 2; ++copy) {
        u8 *fat = disk_image + (size_t)(TEST_RESERVED + copy * TEST_FAT_SECTORS) * 512u;
        put32(fat + 0, 0x0FFFFFF8u);
        put32(fat + 4, 0x0FFFFFFFu);
        put32(fat + 8, 0x0FFFFFFFu);
    }

    /* FAT32 FSInfo sector. */
    u8 *fsi = disk_image + 512u;
    put32(fsi + 0, 0x41615252u);
    put32(fsi + 484, 0x61417272u);
    put32(fsi + 488, TEST_CLUSTERS - 1u);
    put32(fsi + 492, 3u);
    put32(fsi + 508, 0xAA550000u);
}

int main(int argc, char **argv) {
    const size_t image_bytes = (size_t)TEST_SECTORS * 512u;
    disk_image = (u8*)calloc(1, image_bytes);
    if (!disk_image) return fail("could not allocate test image");
    format_test_fat32();

    static struct block_dev_ops block_ops;
    struct block_device dev;
    memset(&dev, 0, sizeof(dev));
    strcpy(dev.name, "testfat");
    dev.sector_count = TEST_SECTORS;
    dev.sector_size = 512;
    dev.private = disk_image;
    block_ops.read = mem_read;
    block_ops.write = mem_write;
    block_ops.ioctl = mem_ioctl;
    dev.ops = &block_ops;

    struct vfs_mount mount;
    memset(&mount, 0, sizeof(mount));
    mount.block_dev = &dev;
    if (fat32_fs_ops.mount(&mount) != VFS_OK) return fail("mount failed");
    if (mount.read_only) return fail("writable memory disk was mounted read-only");

    struct vfs_inode *root = NULL;
    mount.fs_ops = &fat32_fs_ops;
    if (fat32_fs_ops.root(&mount, &root) != VFS_OK || !root)
        return fail("root lookup failed");
    mount.root = root;

    struct vfs_inode *hello = NULL;
    if (fat32_fs_ops.create(root, "hello.txt", VFS_TYPE_REG | VFS_PERM_RWX_ALL, &hello) != VFS_OK)
        return fail("create 8.3 file failed");
    const char text[] = "hello from Pinex FAT32";
    if (hello->ops->write(hello, text, sizeof(text) - 1u, 0) != (int)(sizeof(text) - 1u))
        return fail("write 8.3 file failed");
    char readback[128]; memset(readback, 0, sizeof(readback));
    if (hello->ops->read(hello, readback, sizeof(text) - 1u, 0) != (int)(sizeof(text) - 1u) ||
        memcmp(readback, text, sizeof(text) - 1u) != 0)
        return fail("read-after-write 8.3 file failed");

    struct vfs_inode *longfile = NULL;
    if (fat32_fs_ops.create(root, "hello world from pinex.txt", VFS_TYPE_REG | VFS_PERM_RWX_ALL,
                            &longfile) != VFS_OK)
        return fail("create VFAT long filename failed");
    u8 payload[1800];
    for (u32 i = 0; i < sizeof(payload); ++i) payload[i] = (u8)(i * 37u + 11u);
    if (longfile->ops->write(longfile, payload, sizeof(payload), 0) != (int)sizeof(payload))
        return fail("multi-cluster long-name file write failed");
    u8 verify[sizeof(payload)]; memset(verify, 0, sizeof(verify));
    if (longfile->ops->read(longfile, verify, sizeof(verify), 0) != (int)sizeof(verify) ||
        memcmp(verify, payload, sizeof(payload)) != 0)
        return fail("multi-cluster file read-back failed");

    const char tail[] = "END";
    if (longfile->ops->write(longfile, tail, sizeof(tail) - 1u, 2000) != 3)
        return fail("sparse-offset write failed");
    memset(readback, 0xFF, sizeof(readback));
    if (longfile->ops->read(longfile, readback, 8, 1996) != 7 ||
        readback[0] != 0 || readback[1] != 0 || readback[2] != 0 ||
        readback[3] != 0 || memcmp(readback + 4, tail, 3) != 0)
        return fail("sparse gap was not zero-filled");

    size_t found_ino = 0;
    if (root->ops->find(root, "hello world from pinex.txt", &found_ino) != VFS_OK ||
        found_ino != longfile->ino)
        return fail("VFAT long filename lookup failed");

    char listed[VFS_MAX_NAME]; size_t listed_ino = 0;
    int saw_long = 0;
    for (size_t index = 0; root->ops->readdir(root, index, listed, &listed_ino) == VFS_OK; ++index)
        if (strcmp(listed, "hello world from pinex.txt") == 0) saw_long = 1;
    if (!saw_long) return fail("VFAT long filename readdir failed");

    struct vfs_inode *dir = NULL;
    if (fat32_fs_ops.mkdir(root, "Shared Folder", VFS_TYPE_DIR | VFS_PERM_RWX_ALL, &dir) != VFS_OK)
        return fail("mkdir with VFAT name failed");
    struct vfs_inode *nested = NULL;
    if (fat32_fs_ops.create(dir, "inside.txt", VFS_TYPE_REG | VFS_PERM_RWX_ALL, &nested) != VFS_OK)
        return fail("nested file create failed");
    if (nested->ops->write(nested, "nested", 6, 0) != 6)
        return fail("nested file write failed");
    if (nested->ops->read(nested, readback, 6, 0) != 6 || memcmp(readback, "nested", 6))
        return fail("nested file read failed");

    if (fat32_fs_ops.unlink(dir, "inside.txt", nested) != VFS_OK)
        return fail("nested file unlink failed");
    if (fat32_fs_ops.unlink(root, "Shared Folder", dir) != VFS_OK)
        return fail("empty directory unlink failed");
    if (fat32_fs_ops.truncate(longfile) != VFS_OK || longfile->size != 0)
        return fail("truncate failed");

    if (fat32_fs_ops.unmount(&mount) != VFS_OK) return fail("unmount failed");

    /* Reopen the same block image to verify that FAT and directory metadata
     * survive a full unmount/remount, not just the in-memory inode cache. */
    memset(&mount, 0, sizeof(mount));
    mount.block_dev = &dev;
    if (fat32_fs_ops.mount(&mount) != VFS_OK) return fail("remount failed");
    mount.fs_ops = &fat32_fs_ops;
    root = NULL;
    if (fat32_fs_ops.root(&mount, &root) != VFS_OK || !root)
        return fail("root lookup after remount failed");
    mount.root = root;
    found_ino = 0;
    if (root->ops->find(root, "hello.txt", &found_ino) != VFS_OK)
        return fail("8.3 file missing after remount");
    struct vfs_inode *reopened = NULL;
    if (fat32_fs_ops.load_inode(&mount, (u32)found_ino, &reopened) != VFS_OK || !reopened)
        return fail("load 8.3 inode after remount failed");
    memset(readback, 0, sizeof(readback));
    if (reopened->ops->read(reopened, readback, sizeof(text) - 1u, 0) !=
            (int)(sizeof(text) - 1u) ||
        memcmp(readback, text, sizeof(text) - 1u) != 0)
        return fail("8.3 file data changed after remount");
    if (fat32_fs_ops.unmount(&mount) != VFS_OK) return fail("second unmount failed");

    /* A block device without a write callback must never mount writable. */
    block_ops.write = NULL;
    memset(&mount, 0, sizeof(mount));
    mount.block_dev = &dev;
    if (fat32_fs_ops.mount(&mount) != VFS_OK) return fail("read-only mount failed");
    if (!mount.read_only) return fail("read-only block device was mounted writable");
    mount.fs_ops = &fat32_fs_ops;
    root = NULL;
    if (fat32_fs_ops.root(&mount, &root) != VFS_OK || !root)
        return fail("read-only root lookup failed");
    struct vfs_inode *denied = NULL;
    if (fat32_fs_ops.create(root, "denied.txt", VFS_TYPE_REG | VFS_PERM_RWX_ALL,
                            &denied) != VFS_ERR_READONLY)
        return fail("read-only device accepted file creation");
    if (fat32_fs_ops.unmount(&mount) != VFS_OK) return fail("read-only unmount failed");
    block_ops.write = mem_write;

    if (argc > 1) {
        FILE *f = fopen(argv[1], "wb");
        if (!f) return fail("could not save generated FAT32 image");
        if (fwrite(disk_image, 1, image_bytes, f) != image_bytes) {
            fclose(f);
            return fail("short write saving generated FAT32 image");
        }
        fclose(f);
    }

    free(disk_image);
    puts("FAT32 read/write host regression: PASS (8.3, VFAT LFN, nested dirs, multi-cluster, sparse zero-fill, truncate, unlink, remount persistence, read-only guard)");
    return 0;
}
