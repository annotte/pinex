#include "gfx.h"
#include <string.h>

static void gfx_zero(gfx_surface_t *surface) {
    if (!surface) return;
    u8 *p = (u8 *)surface;
    for (u64 i = 0; i < sizeof(*surface); i++) p[i] = 0;
}

int gfx_init(gfx_surface_t *surface,
             u32 width, u32 height, u32 pitch, u8 bpp,
             void *framebuffer) {
    if (!surface || !framebuffer) return -1;
    if (width == 0 || height == 0) return -1;

    /* Stage 1 keeps the existing GUI pixel format: 32-bit XRGB/RGBX. */
    if (bpp != 32) return -1;
    if (pitch < width * 4U) return -1;

    gfx_zero(surface);

    surface->width = width;
    surface->height = height;
    surface->pitch = pitch;
    surface->bpp = bpp;
    surface->framebuffer = framebuffer;

    surface->backbuffer = (u32 *)kmalloc((u64)width * (u64)height * sizeof(u32));
    if (!surface->backbuffer) {
        gfx_zero(surface);
        return -1;
    }

    surface->initialized = true;
    gfx_mark_dirty_full(surface);
    return 0;
}

void gfx_shutdown(gfx_surface_t *surface) {
    if (!surface) return;
    if (surface->backbuffer) {
        kfree(surface->backbuffer);
        surface->backbuffer = NULL;
    }
    gfx_zero(surface);
}

bool gfx_is_ready(const gfx_surface_t *surface) {
    return surface && surface->initialized && surface->backbuffer &&
           surface->framebuffer && surface->width && surface->height;
}

u32 gfx_width(const gfx_surface_t *surface) {
    return surface ? surface->width : 0;
}

u32 gfx_height(const gfx_surface_t *surface) {
    return surface ? surface->height : 0;
}

u32 gfx_pitch(const gfx_surface_t *surface) {
    return surface ? surface->pitch : 0;
}

u8 gfx_bpp(const gfx_surface_t *surface) {
    return surface ? surface->bpp : 0;
}

u32 *gfx_backbuffer(const gfx_surface_t *surface) {
    return surface ? surface->backbuffer : NULL;
}

void gfx_mark_dirty(gfx_surface_t *surface, int x, int y, int w, int h) {
    if (!gfx_is_ready(surface) || w <= 0 || h <= 0) return;

    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > (int)surface->width)
        w = (int)surface->width - x;
    if (y + h > (int)surface->height)
        h = (int)surface->height - y;
    if (w <= 0 || h <= 0) return;

    if (!surface->dirty_valid) {
        surface->dirty_x0 = x;
        surface->dirty_y0 = y;
        surface->dirty_x1 = x + w;
        surface->dirty_y1 = y + h;
        surface->dirty_valid = true;
        return;
    }

    if (x < surface->dirty_x0) surface->dirty_x0 = x;
    if (y < surface->dirty_y0) surface->dirty_y0 = y;
    if (x + w > surface->dirty_x1) surface->dirty_x1 = x + w;
    if (y + h > surface->dirty_y1) surface->dirty_y1 = y + h;
}

void gfx_mark_dirty_full(gfx_surface_t *surface) {
    if (!surface || !surface->width || !surface->height) return;
    surface->dirty_x0 = 0;
    surface->dirty_y0 = 0;
    surface->dirty_x1 = (int)surface->width;
    surface->dirty_y1 = (int)surface->height;
    surface->dirty_valid = true;
}

void gfx_dirty_reset(gfx_surface_t *surface) {
    if (!surface) return;
    surface->dirty_valid = false;
}

void gfx_put_pixel(gfx_surface_t *surface, u32 x, u32 y, u32 color) {
    if (!gfx_is_ready(surface)) return;
    if (x >= surface->width || y >= surface->height) return;

    surface->backbuffer[(u64)y * surface->width + x] = color;
}

void gfx_fill_rect(gfx_surface_t *surface, u32 x, u32 y,
                   u32 w, u32 h, u32 color) {
    if (!gfx_is_ready(surface) || w == 0 || h == 0) return;

    if (x >= surface->width || y >= surface->height) return;

    if (w > surface->width - x)
        w = surface->width - x;
    if (h > surface->height - y)
        h = surface->height - y;

    for (u32 py = 0; py < h; py++) {
        u32 *dst = &surface->backbuffer[(u64)(y + py) * surface->width + x];
        for (u32 px = 0; px < w; px++)
            dst[px] = color;
    }

    gfx_mark_dirty(surface, (int)x, (int)y, (int)w, (int)h);
}

void gfx_present(gfx_surface_t *surface) {
    if (!gfx_is_ready(surface)) return;

    int x0, y0, x1, y1;
    if (surface->dirty_valid) {
        x0 = surface->dirty_x0;
        y0 = surface->dirty_y0;
        x1 = surface->dirty_x1;
        y1 = surface->dirty_y1;
    } else {
        return;
    }

    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)surface->width) x1 = (int)surface->width;
    if (y1 > (int)surface->height) y1 = (int)surface->height;
    if (x0 >= x1 || y0 >= y1) {
        surface->dirty_valid = false;
        return;
    }

    for (int y = y0; y < y1; y++) {
        u8 *dst_bytes = (u8 *)surface->framebuffer +
                        (u64)y * surface->pitch + (u64)x0 * 4U;
        u32 *src = &surface->backbuffer[(u64)y * surface->width + x0];
        u32 count = (u32)(x1 - x0);

        memcpy(dst_bytes, src, (u64)count * sizeof(u32));
    }

    surface->dirty_valid = false;
}
