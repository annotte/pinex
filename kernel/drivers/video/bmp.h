
#ifndef BMP_H
#define BMP_H

#include "types.h"

typedef struct {
    u32 width;
    u32 height;
    u16 bpp;
    u32 data_size;
    u32 offset;
    u8* data;
    bool top_down;
} bmp_image_t;

int bmp_load(const u8* data, usize size, bmp_image_t* img);
void bmp_draw(bmp_image_t* img, u32 x, u32 y);
void bmp_free(bmp_image_t* img);

#endif