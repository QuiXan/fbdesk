/*
 * Host-side unit tests for fbdesk's touch mapping and protocol parser.
 * Build:  cc -std=gnu11 -O2 -o test_input tests/test_input.c -lm
 * (this file #includes src/input.c to reach its static helpers)
 */
#include "../src/input.c"

#include <assert.h>
#include <stdio.h>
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

static void auto_swap_cases(void)
{
    struct TouchDev td;

    memset(&td, 0, sizeof(td));
    td.sw = 1080;
    td.sh = 2310;
    td.info.swap = -1;
    setup_mapping(&td, -1, 0, 0, 0, 1079, 0, 2309);
    check(td.info.auto_swap == 0 && td.info.swap == 0,
          "portrait fb + portrait touch: no swap");

    td.info.swap = -1;
    setup_mapping(&td, -1, 0, 0, 0, 2309, 0, 1079);
    check(td.info.auto_swap == 1 && td.info.swap == 1,
          "portrait fb + landscape touch: auto swap");

    td.sw = 1080;
    td.sh = 1920;
    td.info.swap = -1;
    setup_mapping(&td, -1, 0, 0, 0, 1079, 0, 1919);
    check(td.info.auto_swap == 0, "1080x1920 + 1080x1920: no swap");

    td.sw = 1920;
    td.sh = 1080;
    td.info.swap = -1;
    setup_mapping(&td, -1, 0, 0, 0, 1919, 0, 1079);
    check(td.info.auto_swap == 0, "landscape fb + landscape touch: no swap");

    td.info.swap = -1;
    setup_mapping(&td, -1, 0, 0, 0, 1079, 0, 1919);
    check(td.info.auto_swap == 1, "landscape fb + portrait touch: auto swap");

    td.sw = 1080;
    td.sh = 2310;
    td.info.swap = -1;
    setup_mapping(&td, 0, 0, 0, 0, 2309, 0, 1079);
    check(td.info.swap == 0, "explicit no-swap overrides heuristic");
}

static void map_cases(void)
{
    struct TouchDev td;
    int x, y;

    memset(&td, 0, sizeof(td));
    td.sw = 1080;
    td.sh = 2310;
    td.info.xmin = 0;
    td.info.xmax = 1079;
    td.info.x_range = 1079;
    td.info.ymin = 0;
    td.info.ymax = 2309;
    td.info.y_range = 2309;
    map_point(&td, 0, 0, &x, &y);
    check(x == 0 && y == 0, "map top-left");
    map_point(&td, 1079, 2309, &x, &y);
    check(x == 1079 && y == 2309, "map bottom-right");
    map_point(&td, 539, 1154, &x, &y);
    check(x >= 538 && x <= 540 && y >= 1153 && y <= 1155,
          "map centre stays near centre");

    td.info.swap = 1;
    td.info.x_range = 2309;
    td.info.y_range = 1079;
    map_point(&td, 0, 0, &x, &y);
    check(x == 0 && y == 0, "swapped map top-left");
    map_point(&td, 2309, 1079, &x, &y);
    check(x == 1079 && y == 2309, "swapped map bottom-right");

    td.info.swap = 0;
    td.info.x_range = 1079;
    td.info.y_range = 2309;
    td.info.flip_x = 1;
    td.info.flip_y = 1;
    map_point(&td, 0, 0, &x, &y);
    check(x == 1079 && y == 2309, "flip both");
}

static void feed(struct TouchDev *td, struct input_event *evs, int n,
                 struct TouchEvent *out, int *outn)
{
    int p[2];
    int got;

    assert(pipe(p) == 0);
    assert(write(p[1], evs, (size_t)n * sizeof(*evs)) ==
           (ssize_t)((size_t)n * sizeof(*evs)));
    close(p[1]);
    td->fd = p[0];
    got = touch_read(td, out, *outn);
    close(p[0]);
    *outn = got;
}

static struct input_event ev(int type, int code, int value)
{
    struct input_event e;
    memset(&e, 0, sizeof(e));
    e.type = (unsigned short)type;
    e.code = (unsigned short)code;
    e.value = value;
    return e;
}

static void protocol_a_test(void)
{
    struct TouchDev td;
    struct TouchEvent out[8];
    int n;
    struct input_event frame1[] = {
        ev(EV_ABS, ABS_MT_TRACKING_ID, 0),
        ev(EV_ABS, ABS_MT_POSITION_X, 539),
        ev(EV_ABS, ABS_MT_POSITION_Y, 1154),
        ev(EV_SYN, SYN_MT_REPORT, 0),
        ev(EV_SYN, SYN_REPORT, 0)
    };
    struct input_event frame2[] = {
        ev(EV_ABS, ABS_MT_TRACKING_ID, 0),
        ev(EV_ABS, ABS_MT_POSITION_X, 800),
        ev(EV_ABS, ABS_MT_POSITION_Y, 1600),
        ev(EV_SYN, SYN_MT_REPORT, 0),
        ev(EV_SYN, SYN_REPORT, 0)
    };
    struct input_event frame3[] = {
        ev(EV_SYN, SYN_MT_REPORT, 0),
        ev(EV_SYN, SYN_REPORT, 0)
    };

    memset(&td, 0, sizeof(td));
    td.fd = -1;
    td.primary = -1;
    td.sw = 1080;
    td.sh = 2310;
    td.has_mt = 1;
    td.has_slot = 0;
    td.has_tracking = 1;
    td.protocol_b = 0;
    setup_mapping(&td, -1, 0, 0, 0, 1079, 0, 2309);

    n = 8;
    feed(&td, frame1, 5, out, &n);
    check(n == 1 && out[0].type == TOUCH_DOWN,
          "protocol A (huawei,ts_kit style): first frame = DOWN");
    check(n == 1 && out[0].x >= 538 && out[0].x <= 540 &&
          out[0].y >= 1153 && out[0].y <= 1155,
          "protocol A: centre coordinates");

    n = 8;
    feed(&td, frame2, 5, out, &n);
    check(n == 1 && out[0].type == TOUCH_MOVE && out[0].x > 750,
          "protocol A: move frame = MOVE");

    n = 8;
    feed(&td, frame3, 2, out, &n);
    check(n == 1 && out[0].type == TOUCH_UP,
          "protocol A: release marker = UP");

    /* Some protocol-A drivers mark the contact with tracking id -1 and
     * still send coordinates; that must count as a release, not a press. */
    {
        struct input_event neg[] = {
            ev(EV_ABS, ABS_MT_TRACKING_ID, -1),
            ev(EV_ABS, ABS_MT_POSITION_X, 200),
            ev(EV_ABS, ABS_MT_POSITION_Y, 300),
            ev(EV_SYN, SYN_MT_REPORT, 0),
            ev(EV_SYN, SYN_REPORT, 0)
        };
        n = 8;
        feed(&td, frame1, 5, out, &n);
        n = 8;
        feed(&td, neg, 5, out, &n);
        check(n == 1 && out[0].type == TOUCH_UP,
              "protocol A: tracking id -1 releases the contact");
    }
}

static void protocol_b_test(void)
{
    struct TouchDev td;
    struct TouchEvent out[8];
    int n;
    struct input_event down[] = {
        ev(EV_ABS, ABS_MT_SLOT, 0),
        ev(EV_ABS, ABS_MT_TRACKING_ID, 42),
        ev(EV_ABS, ABS_MT_POSITION_X, 100),
        ev(EV_ABS, ABS_MT_POSITION_Y, 200),
        ev(EV_SYN, SYN_REPORT, 0)
    };
    struct input_event move[] = {
        ev(EV_ABS, ABS_MT_POSITION_X, 300),
        ev(EV_ABS, ABS_MT_POSITION_Y, 400),
        ev(EV_SYN, SYN_REPORT, 0)
    };
    struct input_event up[] = {
        ev(EV_ABS, ABS_MT_TRACKING_ID, -1),
        ev(EV_SYN, SYN_REPORT, 0)
    };

    memset(&td, 0, sizeof(td));
    td.fd = -1;
    td.primary = -1;
    td.sw = 1080;
    td.sh = 2310;
    td.has_mt = 1;
    td.has_slot = 1;
    td.has_tracking = 1;
    td.protocol_b = 1;
    setup_mapping(&td, -1, 0, 0, 0, 1079, 0, 2309);

    n = 8;
    feed(&td, down, 5, out, &n);
    check(n == 1 && out[0].type == TOUCH_DOWN && out[0].x == 100 &&
          out[0].y == 200, "protocol B: slot/tracking DOWN");
    n = 8;
    feed(&td, move, 3, out, &n);
    check(n == 1 && out[0].type == TOUCH_MOVE && out[0].x == 300 &&
          out[0].y == 400, "protocol B: MOVE");
    n = 8;
    feed(&td, up, 2, out, &n);
    check(n == 1 && out[0].type == TOUCH_UP, "protocol B: tracking -1 = UP");
}

int main(void)
{
    auto_swap_cases();
    map_cases();
    protocol_a_test();
    protocol_b_test();
    printf("%s (%d failures)\n", g_fail ? "FAILED" : "PASS", g_fail);
    return g_fail ? 1 : 0;
}
