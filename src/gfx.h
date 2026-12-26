#ifndef FBDESK_GFX_H
#define FBDESK_GFX_H

#include <stdint.h>

/*
 * Minimal pixel canvas.  The same drawing code is used for the real
 * framebuffer (mapped /dev/fb0) and for the x86 simulator.
 */
struct Gfx {
    uint8_t *pixels;
    int w, h;
    int stride;          /* bytes per line */
    int bpp;             /* 16, 24 or 32 */
    int r_off, r_len;
    int g_off, g_len;
    int b_off, b_len;
    int a_off, a_len;        /* optional alpha channel, set opaque */
    int clip_x, clip_y, clip_w, clip_h;  /* dirty-rect clipping window */
    int origin_x, origin_y;  /* logical (0,0) inside the physical buffer */
};

uint32_t gfx_rgb(const struct Gfx *g, uint8_t r, uint8_t g8, uint8_t b);
void gfx_fill(struct Gfx *g, int x, int y, int w, int h, uint32_t color);
void gfx_pixel(struct Gfx *g, int x, int y, uint32_t color);
void gfx_set_clip(struct Gfx *g, int x, int y, int w, int h);
int gfx_intersects(const struct Gfx *g, int x, int y, int w, int h);
void gfx_round_rect(struct Gfx *g, int x, int y, int w, int h, int radius,
                    uint32_t color);
void gfx_text(struct Gfx *g, int x, int y, const char *s, int scale,
              uint32_t color);
int gfx_text_width(const char *s, int scale);

/* A rectangle in logical screen pixels. */
struct Rect {
    int x, y, w, h;
};

static inline int rect_contains(const struct Rect *r, int x, int y)
{
    return x >= r->x && y >= r->y && x < r->x + r->w && y < r->y + r->h;
}

#endif
