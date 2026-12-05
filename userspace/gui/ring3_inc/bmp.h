#ifndef RING3_BMP_H
#define RING3_BMP_H

#include <types.h>

typedef struct {
    u32 width;
    u32 height;
    u16 bpp;
    u32 data_size;
    u32 offset;
    const u8* data;
    bool top_down;
} bmp_image_t;

/* Декодирует заголовок BMP (data -- весь файл в памяти).
   Заполняет img; img->data указывает внутрь data (не копируется). */
int bmp_load(const u8* data, usize size, bmp_image_t* img);

#endif
