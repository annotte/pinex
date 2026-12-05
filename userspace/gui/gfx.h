#ifndef PINEX_GUI_GFX_H
#define PINEX_GUI_GFX_H

#include "../../include/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    u32 x;
    u32 y;
    u32 w;
    u32 h;
} gfx_rect_t;

typedef struct {
    u32 width;
    u32 height;
    u32 pitch;
    u8  bpp;
    void *framebuffer;
    u32 *backbuffer;
    bool initialized;

    int dirty_x0;
    int dirty_y0;
    int dirty_x1;
    int dirty_y1;
    bool dirty_valid;
} gfx_surface_t;

int  gfx_init(gfx_surface_t *surface,
              u32 width, u32 height, u32 pitch, u8 bpp,
              void *framebuffer);
void gfx_shutdown(gfx_surface_t *surface);

bool gfx_is_ready(const gfx_surface_t *surface);
u32  gfx_width(const gfx_surface_t *surface);
u32  gfx_height(const gfx_surface_t *surface);
u32  gfx_pitch(const gfx_surface_t *surface);
u8   gfx_bpp(const gfx_surface_t *surface);

u32 *gfx_backbuffer(const gfx_surface_t *surface);

void gfx_mark_dirty(gfx_surface_t *surface, int x, int y, int w, int h);
void gfx_mark_dirty_full(gfx_surface_t *surface);
void gfx_dirty_reset(gfx_surface_t *surface);

void gfx_put_pixel(gfx_surface_t *surface, u32 x, u32 y, u32 color);
void gfx_fill_rect(gfx_surface_t *surface, u32 x, u32 y,
                   u32 w, u32 h, u32 color);

void gfx_present(gfx_surface_t *surface);

#ifdef __cplusplus
}
#endif

#endif
