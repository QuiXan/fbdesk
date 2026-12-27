/*
 * Host-side tests for touch-area calibration: config persistence and the
 * stroke/rectangle detection (no framebuffer or evdev needed).
 * Build: cc ... -o test_calib tests/test_calib.c src/fbdev.c src/input.c \
 *               src/gfx.c src/config.c -lm
 * (this file includes src/calib.c to reach its static stroke helpers)
 */
#include "../src/calib.c"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_fail;

static void check(int cond, const char *what)
{
    if (cond) {
        printf("ok   %s\n", what);
    } else {
        printf("FAIL %s\n", what);
        g_fail++;
    }
}

static void ev(struct CalState *st, int type, int x, int y)
{
    struct TouchEvent e;
    e.type = type;
    e.x = x;
    e.y = y;
    calib_event(st, &e);
}

static void reset_state(struct CalState *st, int w, int h)
{
    memset(st, 0, sizeof(*st));
    st->w = w;
    st->h = h;
    st->minx = w;
    st->miny = h;
    st->maxx = st->maxy = -1;
}

static void stroke_test(void)
{
    struct CalState st;

    reset_state(&st, 1080, 1920);
    /* horizontal stroke: left to right, slight finger wobble */
    ev(&st, TOUCH_DOWN, 8, 500);
    ev(&st, TOUCH_MOVE, 500, 507);
    ev(&st, TOUCH_UP, 1072, 512);
    check(st.did_h == 1 && st.did_v == 0 && st.done == 0,
          "horizontal stroke recognized, not done yet");
    /* vertical stroke: top to the dead-area boundary */
    ev(&st, TOUCH_DOWN, 540, 10);
    ev(&st, TOUCH_MOVE, 540, 900);
    ev(&st, TOUCH_UP, 540, 1530);
    check(st.did_v == 1 && st.done == 1, "vertical stroke completes the +");
    check(st.minx == 8 && st.maxx == 1072 && st.miny == 10 && st.maxy == 1530,
          "bounding box covers both strokes");
    check(st.maxx - st.minx + 1 == 1065 && st.maxy - st.miny + 1 == 1521,
          "area size derives from the bounding box");

    reset_state(&st, 1080, 1920);
    ev(&st, TOUCH_DOWN, 100, 500);
    ev(&st, TOUCH_MOVE, 400, 500);
    ev(&st, TOUCH_UP, 500, 500);
    check(st.did_h == 0 && st.done == 0, "short horizontal stroke rejected");
    ev(&st, TOUCH_DOWN, 540, 100);
    ev(&st, TOUCH_MOVE, 540, 300);
    ev(&st, TOUCH_UP, 540, 400);
    check(st.did_v == 0 && st.done == 0, "short vertical stroke rejected");

    /* Losing the UP at the dead-area edge must not lose the stroke. */
    reset_state(&st, 1080, 1920);
    ev(&st, TOUCH_DOWN, 5, 600);
    ev(&st, TOUCH_MOVE, 1075, 600);
    ev(&st, TOUCH_DOWN, 540, 5);   /* no UP for the horizontal stroke */
    ev(&st, TOUCH_MOVE, 540, 1500);
    ev(&st, TOUCH_UP, 540, 1500);
    check(st.did_h == 1 && st.did_v == 1 && st.done == 1,
          "new DOWN finalizes a stroke whose UP was lost");
}

static void config_test(void)
{
    char path[128];
    struct TouchArea a, b;

    snprintf(path, sizeof(path), "/tmp/fbdesk-test-calib-%ld.conf",
             (long)getpid());
    setenv("FBDESK_CONFIG", path, 1);
    unlink(path);
    touch_area_reset();
    check(touch_area_load(&a) == 0, "no config -> no saved area");
    a.x = 3; a.y = 7; a.w = 1000; a.h = 1500;
    check(touch_area_save(&a) == 0, "save calibration config");
    memset(&b, 0, sizeof(b));
    check(touch_area_load(&b) == 1, "load calibration config");
    check(b.x == a.x && b.y == a.y && b.w == a.w && b.h == a.h,
          "calibration values round-trip");
    check(config_update_brightness(123) == 0, "save raw brightness");
    check(config_update_timeout(180) == 0, "save off timeout");
    check(config_update_lock_screen(0) == 0, "save lock-screen toggle");
    check(config_update_bar_height(8) == 0, "save bar height");
    check(config_update_status_margins(12, 5) == 0, "save status margins");
    check(config_update_theme_accent(0x123456) == 0, "save theme accent");
    check(config_update_wifi_backend(1) == 0, "save wifi backend");
    check(config_update_wifi_backend(2) == -1, "reject unsupported wifi backend");
    check(config_update_language(1) == 0, "save language");
    {
        struct FbdeskConfig c;
        check(config_load(&c) == 1 && c.has_area && c.has_brightness &&
              c.has_timeout && c.has_lock_screen && c.has_bar_height &&
              c.has_status_margin_left && c.has_status_margin_right &&
              c.has_theme_accent && c.has_wifi_backend && c.has_language &&
              c.brightness == 123 && c.off_timeout == 180 &&
              c.lock_screen == 0 && c.bar_height == 8 &&
              c.status_margin_left == 12 && c.status_margin_right == 5 &&
              c.theme_accent == 0x123456 && c.wifi_backend == 1 &&
              c.language == 1,
              "area, brightness, timeout, lock-screen, bar height, margins, accent, wifi and language coexist");
        touch_area_reset();
        check(config_load(&c) == 1 && !c.has_area && c.has_brightness &&
              c.brightness == 123 && c.has_timeout && c.off_timeout == 180 &&
              c.has_lock_screen && c.lock_screen == 0 && c.has_bar_height &&
              c.bar_height == 8 && c.has_status_margin_left &&
              c.has_status_margin_right && c.status_margin_left == 12 &&
              c.status_margin_right == 5 && c.has_theme_accent &&
              c.theme_accent == 0x123456 && c.has_wifi_backend &&
              c.wifi_backend == 1 && c.has_language && c.language == 1,
              "reset area keeps brightness, timeout, lock-screen, bar height, margins, accent, wifi and language");
    }
    check(config_update_bar_height(99) == 0, "save clamped bar height");
    {
        struct FbdeskConfig c;
        check(config_load(&c) == 1 && c.has_bar_height && c.bar_height == 10,
              "bar height clamps to 10");
        check(config_update_bar_height(1) == 0, "save low bar height");
        check(config_load(&c) == 1 && c.bar_height == 4,
              "bar height clamps to 4");
    }
    touch_area_reset();
    check(touch_area_load(&b) == 0, "reset removes calibration config");
    unlink(path);
}

static void render_test(void)
{
    struct FbDev fb;
    struct CalState st;
    uint8_t *px = calloc((size_t)1080 * 1920 * 4, 1);
    int drew;

    memset(&fb, 0, sizeof(fb));
    fb.phys_w = 1080;
    fb.phys_h = 1920;
    fb.gfx.pixels = px;
    fb.gfx.w = 1080;
    fb.gfx.h = 1920;
    fb.gfx.stride = 1080 * 4;
    fb.gfx.bpp = 32;
    fb.gfx.r_off = 0; fb.gfx.r_len = 8;
    fb.gfx.g_off = 8; fb.gfx.g_len = 8;
    fb.gfx.b_off = 16; fb.gfx.b_len = 8;
    gfx_set_clip(&fb.gfx, 0, 0, 1080, 1920);
    reset_state(&st, 1080, 1920);
    calib_render(&fb, &st);
    drew = px[0] || px[1] || px[2];
    ev(&st, TOUCH_DOWN, 10, 600);
    ev(&st, TOUCH_MOVE, 540, 605);
    ev(&st, TOUCH_UP, 1070, 610);
    ev(&st, TOUCH_DOWN, 540, 10);
    ev(&st, TOUCH_MOVE, 540, 800);
    ev(&st, TOUCH_UP, 540, 1500);
    calib_render(&fb, &st);
    check(drew && st.done, "calibration screen renders initial and done states");
    free(px);
}

int main(void)
{
    stroke_test();
    config_test();
    render_test();
    printf("%s (%d failures)\n", g_fail ? "FAILED" : "PASS", g_fail);
    return g_fail ? 1 : 0;
}
