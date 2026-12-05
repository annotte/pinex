// kernel/fs/fb_dev.c
#include <vfs.h>
#include <vga.h>
#include <string.h>
#include <mm.h>
#include <paging.h>
#include <process.h>
#include <user_copy.h>

struct fb_var_screeninfo {
    unsigned int xres;
    unsigned int yres;
    unsigned int xres_virtual;
    unsigned int yres_virtual;
    unsigned int xoffset;
    unsigned int yoffset;
    unsigned int bits_per_pixel;
    unsigned int grayscale;
    unsigned int red;
    unsigned int green;
    unsigned int blue;
    unsigned int transp;
};

struct fb_fix_screeninfo {
    char id[16];
    unsigned long smem_start;
    unsigned int smem_len;
    unsigned int type;
    unsigned int type_aux;
    unsigned int visual;
    unsigned short xpanstep;
    unsigned short ypanstep;
    unsigned short ywrapstep;
    unsigned int line_length;
    unsigned long mmio_start;
    unsigned int mmio_len;
    unsigned int accel;
};

// Для mmap используем стандартный интерфейс VFS
// В твоей VFS mmap вызывается через vfs_mmap или подобную функцию
static int fb_mmap(struct vfs_file *file, u64 addr, u64 length, u64 prot, u64 flags, u64 offset) {
    (void)file; (void)prot; (void)flags; (void)offset;
    
    process_t *cur = process_get_current();
    if (!cur || !cur->is_user) return -1;
    
    if (!using_framebuffer) {
        return -1;
    }
    
    u64 fb_phys = (u64)fb.address;
    u64 fb_size = fb.pitch * fb.height;
    
    if (length > fb_size) length = fb_size;
    if (length == 0) return -1;
    
    addr &= ~0xFFFULL;
    
    u64 pages = (length + PAGE_SIZE - 1) / PAGE_SIZE;
    u64 page_flags = PAGE_PRESENT | PAGE_WRITE | PAGE_USER;
    
    for (u64 i = 0; i < pages; i++) {
        u64 phys = fb_phys + i * PAGE_SIZE;
        u64 vaddr = addr + i * PAGE_SIZE;
        paging_map_page(cur->pml4, vaddr, phys, page_flags);
    }
    
    return 0;
}

// ioctl - используем стандартный интерфейс
static int fb_ioctl(struct vfs_file *file, unsigned long request, unsigned long arg) {
    (void)file;
    
    if (request == 0x4600) {  // FBIOGET_VSCREENINFO
        if (!using_framebuffer) return -1;
        
        struct fb_var_screeninfo info;
        kmemset(&info, 0, sizeof(info));
        
        info.xres = fb.width;
        info.yres = fb.height;
        info.xres_virtual = fb.width;
        info.yres_virtual = fb.height;
        info.xoffset = 0;
        info.yoffset = 0;
        info.bits_per_pixel = fb.bpp;
        info.grayscale = 0;
        info.red = 16;
        info.green = 8;
        info.blue = 0;
        info.transp = 24;
        
        if (copy_to_user(arg, &info, sizeof(info)) < 0) return -1;
        return 0;
    }
    
    if (request == 0x4602) {  // FBIOGET_FSCREENINFO
        if (!using_framebuffer) return -1;
        
        struct fb_fix_screeninfo info;
        kmemset(&info, 0, sizeof(info));
        
        kstrcpy(info.id, "Pinex FB");
        info.smem_start = (unsigned long)fb.address;
        info.smem_len = fb.pitch * fb.height;
        info.type = 0;
        info.type_aux = 0;
        info.visual = 0;
        info.xpanstep = 1;
        info.ypanstep = 1;
        info.ywrapstep = 0;
        info.line_length = fb.pitch;
        info.mmio_start = 0;
        info.mmio_len = 0;
        info.accel = 0;
        
        if (copy_to_user(arg, &info, sizeof(info)) < 0) return -1;
        return 0;
    }
    
    return -1;
}

// Стандартные операции VFS
static int fb_read(struct vfs_file *file, void *buf, size_t count) {
    (void)file; (void)buf; (void)count;
    return 0;  // Не поддерживается
}

static int fb_write(struct vfs_file *file, const void *buf, size_t count) {
    (void)file; (void)buf;
    // Просто притворяемся, что записали
    // DOOM пишет напрямую через mmap, эта функция не используется
    return (int)count;
}

static int fb_close(struct vfs_file *file) {
    (void)file;
    return 0;
}

// Операции для VFS - используем только read/write/seek/close
static struct vfs_file_ops fb_ops = {
    .read = fb_read,
    .write = fb_write,
    .seek = NULL,
    .close = fb_close,
};

// Функция для получения ops
struct vfs_file_ops* fb_get_ops(void) {
    return &fb_ops;
}