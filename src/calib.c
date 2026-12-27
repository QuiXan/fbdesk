#define _GNU_SOURCE
#include "calib.h"
#include "theme.h"
#include "fbdev.h"
#include "input.h"
#include "lang.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CAL_MIN_H_PCT 70
#define CAL_MIN_V_PCT 35

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

struct CalState {
    int w, h;
    int minx, maxx, miny, maxy;
    int any;
    int curx, cury, cur_ok;
    int stroke;
    int sxmin, sxmax, symin, symax;
    int did_h, did_v, done;
    long long done_at;
};

static uint32_t col(struct Gfx *g, int r, int gc, int b)
{
    return gfx_rgb(g, (uint8_t)r, (uint8_t)gc, (uint8_t)b);
}

static void text_center(struct Gfx *g, int cx, int y, const char *s, int scale,
                        uint32_t color)
{
    gfx_text(g, cx - gfx_text_width(s, scale) / 2, y, s, scale, color);
}

static void outline(struct Gfx *g, int x, int y, int w, int h, int t,
                    uint32_t color)
{
    gfx_fill(g, x, y, w, t, color);
    gfx_fill(g, x, y + h - t, w, t, color);
    gfx_fill(g, x, y, t, h, color);
    gfx_fill(g, x + w - t, y, t, h, color);
}

static void calib_render(struct FbDev *fb, const struct CalState *st)
{
    struct Gfx *g = &fb->gfx;
    int w = st->w, h = st->h;
    int u = (w < h ? w : h) / 360;
    int ts, bs, y, i;
    char buf[160];
    uint32_t bg = col(g, 9, 13, 20);
    uint32_t fg = theme_col(g, &fb_theme.fg);
    uint32_t dim = theme_col(g, &fb_theme.dim);
    uint32_t green = theme_col(g, &fb_theme.ok);
    uint32_t amber = theme_col(g, &fb_theme.warn);
    uint32_t accent = theme_col(g, &fb_theme.accent);
    static const char *const lines[] = {
        "Draw a large + on the touchscreen.",
        "1) horizontal stroke: left edge to right edge",
        "2) vertical stroke: top to the lowest touchable point",
        "Dragging into the dead area is fine; the line just stops.",
        "Lift your finger between the two strokes."
    };

    if (u < 1)
        u = 1;
    ts = u < 3 ? 3 : u;
    if (ts > 8)
        ts = 8;
    bs = u > 2 ? 2 : 1;
    if (w < 700)
        bs = 1;

    gfx_set_clip(g, 0, 0, w, h);
    gfx_fill(g, 0, 0, w, h, bg);

    /* thin crosshair under the finger */
    if (st->cur_ok) {
        gfx_fill(g, st->curx - 1, 0, 2, h, col(g, 46, 72, 108));
        gfx_fill(g, 0, st->cury - 1, w, 2, col(g, 46, 72, 108));
    }
    /* detected bounding box */
    if (st->any) {
        int rw = st->maxx - st->minx + 1;
        int rh = st->maxy - st->miny + 1;
        int t = u > 3 ? u : 3;
        outline(g, st->minx, st->miny, rw, rh, t,
                st->did_h && st->did_v ? green : accent);
    }

    text_center(g, w / 2, h * 6 / 100, T("TOUCH CALIBRATION"), ts, fg);
    y = h * 6 / 100 + 16 * ts + 16 * u;
    for (i = 0; i < (int)(sizeof(lines) / sizeof(lines[0])); i++) {
        text_center(g, w / 2, y, T(lines[i]), bs, dim);
        y += 22 * bs;
    }
    y += 14 * u;

    if (st->done) {
        snprintf(buf, sizeof(buf), T("Calibrated: %dx%d at (%d,%d)"),
                 st->maxx - st->minx + 1, st->maxy - st->miny + 1,
                 st->minx, st->miny);
        text_center(g, w / 2, y, buf, bs, green);
        y += 22 * bs;
        text_center(g, w / 2, y, T("Reloading desktop..."), bs, fg);
    } else {
        snprintf(buf, sizeof(buf), T("Horizontal: %s     Vertical: %s"),
                 T(st->did_h ? "OK" : "waiting"),
                 T(st->did_v ? "OK" : "waiting"));
        text_center(g, w / 2, y, buf, bs,
                    (st->did_h || st->did_v) ? amber : fg);
        y += 22 * bs;
        if (st->any) {
            snprintf(buf, sizeof(buf), T("touched area: %dx%d at (%d,%d)"),
                     st->maxx - st->minx + 1, st->maxy - st->miny + 1,
                     st->minx, st->miny);
            text_center(g, w / 2, y, buf, bs, dim);
        }
    }
}

static int clamp_i(int v, int lo, int hi)
{
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

static void finish_stroke(struct CalState *st)
{
    int hs, vs;

    if (!st->stroke)
        return;
    hs = st->sxmax - st->sxmin;
    vs = st->symax - st->symin;
    if (hs * 100 >= st->w * CAL_MIN_H_PCT && hs > vs)
        st->did_h = 1;
    if (vs * 100 >= st->h * CAL_MIN_V_PCT && vs > hs)
        st->did_v = 1;
    st->stroke = 0;
    if (st->did_h && st->did_v) {
        st->done = 1;
        st->done_at = now_ms();
    }
}

static void add_extent(struct CalState *st, int x, int y)
{
    if (x < st->sxmin) st->sxmin = x;
    if (x > st->sxmax) st->sxmax = x;
    if (y < st->symin) st->symin = y;
    if (y > st->symax) st->symax = y;
    if (x < st->minx) st->minx = x;
    if (x > st->maxx) st->maxx = x;
    if (y < st->miny) st->miny = y;
    if (y > st->maxy) st->maxy = y;
    st->any = 1;
}

static void calib_event(struct CalState *st, const struct TouchEvent *ev)
{
    int x = clamp_i(ev->x, 0, st->w - 1);
    int y = clamp_i(ev->y, 0, st->h - 1);

    if (st->done)
        return;
    st->curx = x;
    st->cury = y;
    st->cur_ok = 1;

    if (ev->type == TOUCH_DOWN) {
        /* If an UP was lost at the dead-area edge, finish the old stroke
         * before starting this one. */
        finish_stroke(st);
        if (st->done)
            return;
        st->stroke = 1;
        st->sxmin = st->sxmax = x;
        st->symin = st->symax = y;
        add_extent(st, x, y);
        return;
    }
    if (!st->stroke)
        return;
    if (ev->type == TOUCH_MOVE) {
        add_extent(st, x, y);
    } else if (ev->type == TOUCH_UP) {
        add_extent(st, x, y);
        finish_stroke(st);
    }
}

int calibration_run(const char *fb_path, const char *touch_path,
                    int swap_req, int flip_x, int flip_y, int grab)
{
    struct FbDev fb;
    struct TouchDev td;
    struct CalState st;
    struct TouchEvent ev[32];
    char err[256];
    struct pollfd pfd;
    long long last_draw = 0;
    int dirty = 1;

    if (fbdev_open(&fb, fb_path, err, sizeof(err)) != 0) {
        fprintf(stderr, "fbdesk: calibration framebuffer: %s\n", err);
        return -1;
    }
    if (touch_open(&td, touch_path, fb.phys_w, fb.phys_h, swap_req,
                   flip_x, flip_y, grab, err, sizeof(err)) != 0) {
        fprintf(stderr, "fbdesk: calibration touch: %s\n", err);
        fbdev_close(&fb);
        return -1;
    }

    memset(&st, 0, sizeof(st));
    st.w = fb.phys_w;
    st.h = fb.phys_h;
    st.minx = st.w;
    st.miny = st.h;
    st.maxx = st.maxy = -1;

    fbdev_clear(&fb);
    while (1) {
        long long now = now_ms();

        if (dirty && now - last_draw >= 16) {
            calib_render(&fb, &st);
            fbdev_present(&fb);
            last_draw = now;
            dirty = 0;
        }
        if (st.done && now - st.done_at >= 900)
            break;

        pfd.fd = td.fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        if (poll(&pfd, 1, 10) > 0 && (pfd.revents & POLLIN)) {
            int n = touch_read(&td, ev, 32), i;
            for (i = 0; i < n; i++)
                calib_event(&st, &ev[i]);
            if (n > 0)
                dirty = 1;
        }
    }

    {
        struct TouchArea area;
        area.x = st.minx;
        area.y = st.miny;
        area.w = st.maxx - st.minx + 1;
        area.h = st.maxy - st.miny + 1;
        if (area.x < 0) area.x = 0;
        if (area.y < 0) area.y = 0;
        fprintf(stderr, "fbdesk: touch area %dx%d at (%d,%d)\n",
                area.w, area.h, area.x, area.y);
        if (touch_area_save(&area) != 0) {
            fprintf(stderr, "fbdesk: cannot save calibration\n");
            touch_close(&td);
            fbdev_clear(&fb);
            fbdev_close(&fb);
            return -1;
        }
    }
    touch_close(&td);
    fbdev_clear(&fb);
    fbdev_close(&fb);
    return 0;
}
