
#include "bmp.h"
#include "vga.h"
#include "../../include/string.h"
#include "../../include/io.h"

extern framebuffer_info_t fb;
extern int using_framebuffer;

int bmp_load(const u8* data, usize size, bmp_image_t* img) {
    if (!data || !img || size < 54) return -1;
    
    if (data[0] != 'B' || data[1] != 'M') return -1;
    
    u32 file_size = *(u32*)&data[2];
    u32 data_offset = *(u32*)&data[10];
    
    u32 header_size = *(u32*)&data[14];
    if (header_size < 40) return -1;
    
    i32 width = *(i32*)&data[18];
    i32 height = *(i32*)&data[22];
    
    if (width < 0) width = -width;
    if (height < 0) height = -height;
    
    u16 bpp = *(u16*)&data[28];
    if (bpp != 24 && bpp != 32 && bpp != 16 && bpp != 8) return -1;
    
    u32 compression = *(u32*)&data[30];
    if (compression != 0 && compression != 3) return -1;
    
    img->width = (u32)width;
    img->height = (u32)height;
    img->bpp = bpp;
    img->offset = data_offset;
    img->data = (u8*)data;
    img->top_down = (*(i32*)&data[22] < 0);
    
    u32 row_size = ((img->bpp * img->width + 31) / 32) * 4;
    img->data_size = row_size * img->height;
    
    return 0;
}

void bmp_draw(bmp_image_t* img, u32 x, u32 y) {
    if (!img || !img->data || !using_framebuffer) return;
    
    u32 start_x = x;
    u32 start_y = y;
    
    if (start_x >= fb.width || start_y >= fb.height) return;
    
    u32 row_size = ((img->bpp * img->width + 31) / 32) * 4;
    u32 bpp_bytes = img->bpp / 8;
    
    for (u32 py = 0; py < img->height; py++) {
        u32 src_y = img->top_down ? py : (img->height - 1 - py);
        
        if (start_y + py >= fb.height) break;
        
        for (u32 px = 0; px < img->width; px++) {
            if (start_x + px >= fb.width) break;
            
            u32 pixel_offset = img->offset + src_y * row_size + px * bpp_bytes;
            
            u8 b = img->data[pixel_offset];
            u8 g = img->data[pixel_offset + 1];
            u8 r = img->data[pixel_offset + 2];
            
            u32 color;
            if (img->bpp == 32) {
                u8 a = img->data[pixel_offset + 3];
                if (a == 0) continue;
                color = (r << 16) | (g << 8) | b;
            } else {
                color = (r << 16) | (g << 8) | b;
            }
            
            u32* pixel = (u32*)((u8*)fb.address + (start_y + py) * fb.pitch + (start_x + px) * 4);
            *pixel = color;
        }
    }
}

void bmp_free(bmp_image_t* img) {
    if (img) {
        img->data = 0;
    }
}