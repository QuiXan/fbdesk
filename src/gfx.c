#include "gfx.h"
#include "font8x16.h"
#include "lang.h"

#include <string.h>

uint32_t gfx_rgb(const struct Gfx *g, uint8_t r, uint8_t g8, uint8_t b)
{
    uint32_t v = 0;

    if (g->r_len)
        v |= ((uint32_t)(r >> (8 - g->r_len)) &
              ((1u << g->r_len) - 1u)) << g->r_off;
    if (g->g_len)
        v |= ((uint32_t)(g8 >> (8 - g->g_len)) &
              ((1u << g->g_len) - 1u)) << g->g_off;
    if (g->b_len)
        v |= ((uint32_t)(b >> (8 - g->b_len)) &
              ((1u << g->b_len) - 1u)) << g->b_off;
    /* Vendor overlays (notably Hisilicon DSS with BGRA8888) alpha-blend
     * the framebuffer.  An alpha value of 0 would make the whole desktop
     * invisible, so always program the alpha channel as opaque. */
    if (g->a_len)
        v |= ((1u << g->a_len) - 1u) << g->a_off;
    return v;
}

void gfx_set_clip(struct Gfx *g, int x, int y, int w, int h)
{
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > g->w)
        w = g->w - x;
    if (y + h > g->h)
        h = g->h - y;
    if (w < 0)
        w = 0;
    if (h < 0)
        h = 0;
    g->clip_x = x;
    g->clip_y = y;
    g->clip_w = w;
    g->clip_h = h;
}

int gfx_intersects(const struct Gfx *g, int x, int y, int w, int h)
{
    int x0 = x > g->clip_x ? x : g->clip_x;
    int y0 = y > g->clip_y ? y : g->clip_y;
    int x1 = x + w < g->clip_x + g->clip_w ? x + w : g->clip_x + g->clip_w;
    int y1 = y + h < g->clip_y + g->clip_h ? y + h : g->clip_y + g->clip_h;

    return x <= x0 && x0 < x1 && y <= y0 && y0 < y1 && w > 0 && h > 0;
}

void gfx_pixel(struct Gfx *g, int x, int y, uint32_t color)
{
    uint8_t *p;

    if (x < g->clip_x || y < g->clip_y ||
        x >= g->clip_x + g->clip_w || y >= g->clip_y + g->clip_h)
        return;
    p = g->pixels + (size_t)(y + g->origin_y) * g->stride +
        (size_t)(x + g->origin_x) * (g->bpp >> 3);
    if (g->bpp == 32) {
        uint32_t v = color;
        memcpy(p, &v, 4);
    } else if (g->bpp == 24) {
        p[0] = (uint8_t)color;
        p[1] = (uint8_t)(color >> 8);
        p[2] = (uint8_t)(color >> 16);
    } else if (g->bpp == 16) {
        uint16_t v = (uint16_t)color;
        memcpy(p, &v, 2);
    }
}

void gfx_fill(struct Gfx *g, int x, int y, int w, int h, uint32_t color)
{
    int x0, y0, x1, y1, yy, xx;

    if (w <= 0 || h <= 0)
        return;
    x0 = x < g->clip_x ? g->clip_x : x;
    y0 = y < g->clip_y ? g->clip_y : y;
    x1 = x + w > g->clip_x + g->clip_w ? g->clip_x + g->clip_w : x + w;
    y1 = y + h > g->clip_y + g->clip_h ? g->clip_y + g->clip_h : y + h;
    if (x0 >= x1 || y0 >= y1)
        return;
    for (yy = y0; yy < y1; yy++) {
        uint8_t *row = g->pixels + (size_t)(yy + g->origin_y) * g->stride;
        for (xx = x0; xx < x1; xx++) {
            uint8_t *p = row + (size_t)(xx + g->origin_x) * (g->bpp >> 3);
            if (g->bpp == 32) {
                uint32_t v = color;
                memcpy(p, &v, 4);
            } else if (g->bpp == 24) {
                p[0] = (uint8_t)color;
                p[1] = (uint8_t)(color >> 8);
                p[2] = (uint8_t)(color >> 16);
            } else if (g->bpp == 16) {
                uint16_t v = (uint16_t)color;
                memcpy(p, &v, 2);
            }
        }
    }
}

static int isqrt_i(int v)
{
    int r = 0, bit = 1 << 14;

    while (bit > v)
        bit >>= 2;
    while (bit) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

void gfx_round_rect(struct Gfx *g, int x, int y, int w, int h, int radius,
                    uint32_t color)
{
    int i, r = radius;

    if (w <= 0 || h <= 0)
        return;
    if (r > w / 2)
        r = w / 2;
    if (r > h / 2)
        r = h / 2;
    if (r <= 1) {
        gfx_fill(g, x, y, w, h, color);
        return;
    }
    gfx_fill(g, x, y + r, w, h - 2 * r, color);
    for (i = 0; i < r; i++) {
        int dy = r - 1 - i;
        int inset = r - isqrt_i(r * r - dy * dy);
        gfx_fill(g, x + inset, y + i, w - 2 * inset, 1, color);
        gfx_fill(g, x + inset, y + h - 1 - i, w - 2 * inset, 1, color);
    }
}

static int utf8_next(const unsigned char *s, uint32_t *cp)
{
    if (s[0] < 0x80) {
        *cp = s[0];
        return 1;
    }
    if ((s[0] & 0xe0) == 0xc0 && (s[1] & 0xc0) == 0x80) {
        *cp = ((uint32_t)(s[0] & 0x1f) << 6) | (uint32_t)(s[1] & 0x3f);
        return 2;
    }
    if ((s[0] & 0xf0) == 0xe0 && (s[1] & 0xc0) == 0x80 &&
        (s[2] & 0xc0) == 0x80) {
        *cp = ((uint32_t)(s[0] & 0x0f) << 12) |
              ((uint32_t)(s[1] & 0x3f) << 6) | (uint32_t)(s[2] & 0x3f);
        return 3;
    }
    if ((s[0] & 0xf8) == 0xf0 && (s[1] & 0xc0) == 0x80 &&
        (s[2] & 0xc0) == 0x80 && (s[3] & 0xc0) == 0x80) {
        *cp = ((uint32_t)(s[0] & 0x07) << 18) |
              ((uint32_t)(s[1] & 0x3f) << 12) |
              ((uint32_t)(s[2] & 0x3f) << 6) | (uint32_t)(s[3] & 0x3f);
        return 4;
    }
    *cp = '?';
    return 1;
}

static void draw_bitmap(struct Gfx *g, int x, int y, const unsigned char *bits,
                        int bytes, int scale, uint32_t color)
{
    int cy, cx, sy, sx;

    if (!gfx_intersects(g, x, y, bytes * 8 * scale, 16 * scale))
        return;
    for (cy = 0; cy < 16; cy++) {
        for (cx = 0; cx < bytes * 8; cx++) {
            if (!(bits[cy * bytes + cx / 8] & (0x80u >> (cx % 8))))
                continue;
            for (sy = 0; sy < scale; sy++)
                for (sx = 0; sx < scale; sx++)
                    gfx_pixel(g, x + cx * scale + sx,
                              y + cy * scale + sy, color);
        }
    }
}

int gfx_text_width(const char *s, int scale)
{
    int width = 0;

    if (scale < 1)
        scale = 1;
    while (*s) {
        uint32_t cp;
        int n = utf8_next((const unsigned char *)s, &cp);
        if (cp >= 0x80 && lang_font_glyph(cp))
            width += 16 * scale;
        else
            width += 8 * scale;
        s += n;
    }
    return width;
}

void gfx_text(struct Gfx *g, int x, int y, const char *s, int scale,
              uint32_t color)
{
    if (scale < 1)
        scale = 1;
    if (!s[0] || !gfx_intersects(g, x, y, gfx_text_width(s, scale),
                                 16 * scale))
        return;
    while (*s) {
        uint32_t cp;
        int n = utf8_next((const unsigned char *)s, &cp);
        const unsigned char *zh = cp >= 0x80 ? lang_font_glyph(cp) : NULL;

        if (zh) {
            draw_bitmap(g, x, y, zh, 2, scale, color);
            x += 16 * scale;
        } else {
            unsigned char c = 0x20 <= cp && cp <= 0x7e ? (unsigned char)cp : '?';
            draw_bitmap(g, x, y, font8x16 + (size_t)c * 16, 1, scale, color);
            x += 8 * scale;
        }
        s += n;
    }
}
