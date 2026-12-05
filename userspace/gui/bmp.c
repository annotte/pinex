#include "bmp.h"
#include <types.h>

int bmp_load(const u8* data, usize size, bmp_image_t* img) {
    if (!data || !img || size < 54) return -1;

    if (data[0] != 'B' || data[1] != 'M') return -1;

    u32 header_size = *(u32*)&data[14];
    if (header_size < 40) return -1;

    i32 width  = *(i32*)&data[18];
    i32 height = *(i32*)&data[22];

    if (width  < 0) width  = -width;
    if (height < 0) height = -height;

    u16 bpp = *(u16*)&data[28];
    if (bpp != 24 && bpp != 32 && bpp != 16 && bpp != 8) return -1;

    u32 compression = *(u32*)&data[30];
    if (compression != 0 && compression != 3) return -1;

    img->width    = (u32)width;
    img->height   = (u32)height;
    img->bpp      = bpp;
    img->offset   = *(u32*)&data[10];
    img->data     = data;
    img->top_down = (*(i32*)&data[22] < 0);

    u32 row_size = ((img->bpp * img->width + 31) / 32) * 4;
    img->data_size = row_size * img->height;

    return 0;
}
