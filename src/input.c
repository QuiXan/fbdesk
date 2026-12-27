#define _GNU_SOURCE
#include "input.h"

#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/input.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#ifndef INPUT_PROP_DIRECT
#define INPUT_PROP_DIRECT 0x01
#endif

static int test_bit(const unsigned char *bits, int bit)
{
    return (bits[bit >> 3] >> (bit & 7)) & 1;
}

static const char *const touch_words[] = {
    "touch", "ts_kit", "tpd", "synaptics", "goodix", "focaltech", "fts",
    "atmel", "mxt", "elan", "gt1x", "gt9", "silead", "novatek", "ilitek",
    "himax", "melfas", "pixcir", "raydium", "chipone", "cyttsp", "sec_ts",
    "sec_touch", "ft5", "ft6", "msm_ts", "himax", NULL
};

static int name_is_touch(const char *name)
{
    int i;
    for (i = 0; touch_words[i]; i++)
        if (strcasestr(name, touch_words[i]))
            return 1;
    return 0;
}

static double aspect_score(double w, double h, double sw, double sh)
{
    double a = w * sh, b = h * sw;
    double den = a + b;
    if (den <= 0)
        return 1.0;
    return fabs(a - b) / den;
}

static void setup_mapping(struct TouchDev *td, int swap_req, int flip_x,
                          int flip_y, int xmin, int xmax, int ymin, int ymax)
{
    struct TouchInfo *ti = &td->info;
    int xr, yr;

    if (xmax <= xmin)
        xmax = xmin + td->sw - 1;
    if (ymax <= ymin)
        ymax = ymin + td->sh - 1;
    xr = xmax - xmin;
    yr = ymax - ymin;
    if (xr <= 0) xr = 1;
    if (yr <= 0) yr = 1;
    ti->xmin = (unsigned)xmin;
    ti->xmax = (unsigned)xmax;
    ti->ymin = (unsigned)ymin;
    ti->ymax = (unsigned)ymax;
    ti->x_range = xr;
    ti->y_range = yr;
    ti->auto_swap = aspect_score(xr, yr, td->sw, td->sh) >
                    aspect_score(yr, xr, td->sw, td->sh) ? 1 : 0;
    ti->swap = swap_req < 0 ? ti->auto_swap : (swap_req ? 1 : 0);
    ti->flip_x = flip_x ? 1 : 0;
    ti->flip_y = flip_y ? 1 : 0;
}

static void fill_geometry(struct TouchDev *td, int fd)
{
    struct input_absinfo xi, yi;
    unsigned char absbits[(ABS_MAX / 8) + 1];
    int have_mt, have_single, r;

    memset(absbits, 0, sizeof(absbits));
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(absbits)), absbits);
    have_mt = test_bit(absbits, ABS_MT_POSITION_X) &&
              test_bit(absbits, ABS_MT_POSITION_Y);
    have_single = test_bit(absbits, ABS_X) && test_bit(absbits, ABS_Y);
    td->has_mt = have_mt;
    td->has_slot = test_bit(absbits, ABS_MT_SLOT);
    td->has_tracking = test_bit(absbits, ABS_MT_TRACKING_ID);
    td->protocol_b = have_mt && td->has_slot;

    memset(&xi, 0, sizeof(xi));
    memset(&yi, 0, sizeof(yi));
    if (have_mt) {
        r = ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &xi);
        if (r == 0)
            r = ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &yi);
        if (r == 0) {
            setup_mapping(td, td->info.swap, td->info.flip_x, td->info.flip_y,
                          xi.minimum, xi.maximum, yi.minimum, yi.maximum);
            return;
        }
    }
    if (have_single) {
        ioctl(fd, EVIOCGABS(ABS_X), &xi);
        ioctl(fd, EVIOCGABS(ABS_Y), &yi);
        setup_mapping(td, td->info.swap, td->info.flip_x, td->info.flip_y,
                      xi.minimum, xi.maximum, yi.minimum, yi.maximum);
        return;
    }
    setup_mapping(td, td->info.swap, td->info.flip_x, td->info.flip_y,
                  0, td->sw - 1, 0, td->sh - 1);
}

/*
 * Open and classify one evdev node.  Returns:
 *   1  candidate, and score is set
 *   0  not a touchscreen
 *  -1  open/ioctl error
 */
static int classify_node(int fd, int *score)
{
    unsigned char evbits[(EV_MAX / 8) + 1];
    unsigned char absbits[(ABS_MAX / 8) + 1];
    unsigned char keybits[(KEY_MAX / 8) + 1];
    unsigned char propbits[(INPUT_PROP_MAX / 8) + 1];
    char name[80] = "";
    int s = 0;
    int has_mt, has_single, direct, pointer, btn_touch, kw;

    memset(evbits, 0, sizeof(evbits));
    memset(absbits, 0, sizeof(absbits));
    memset(keybits, 0, sizeof(keybits));
    memset(propbits, 0, sizeof(propbits));
    /* Old kernels (e.g. 3.10) return the number of bytes copied from
     * variable-length EVIOCG* handlers, while newer ones return 0.
     * Only a negative return value is an error. */
    if (ioctl(fd, EVIOCGBIT(0, sizeof(evbits)), evbits) < 0)
        return -1;
    if (!test_bit(evbits, EV_ABS) || !test_bit(evbits, EV_SYN))
        return 0;
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(absbits)), absbits);
    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybits)), keybits);
    ioctl(fd, EVIOCGPROP(sizeof(propbits)), propbits);
    ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
    name[sizeof(name) - 1] = 0;

    has_mt = test_bit(absbits, ABS_MT_POSITION_X) &&
             test_bit(absbits, ABS_MT_POSITION_Y);
    has_single = test_bit(absbits, ABS_X) && test_bit(absbits, ABS_Y);
    if (!has_mt && !has_single)
        return 0;
    direct = test_bit(propbits, INPUT_PROP_DIRECT);
    pointer = test_bit(propbits, INPUT_PROP_POINTER);
    btn_touch = test_bit(keybits, BTN_TOUCH) || test_bit(keybits, BTN_LEFT);
    if (strcasestr(name, "touchpad") || strcasestr(name, "trackpad"))
        return 0;
    kw = name_is_touch(name);
    if (!(direct || btn_touch || kw || has_mt))
        return 0;
    if (pointer && !kw)
        return 0;

    if (direct) s += 30;
    if (has_mt) s += 25;
    if (btn_touch) s += 10;
    if (kw) s += 50;
    if (test_bit(absbits, ABS_MT_SLOT)) s += 5;
    if (test_bit(absbits, ABS_MT_TRACKING_ID)) s += 5;
    if (pointer) s -= 20;
    if (strcasestr(name, "mouse") || strcasestr(name, "keyboard") ||
        strcasestr(name, "accelerom") || strcasestr(name, "gyro"))
        s -= 100;
    *score = s;
    return s > 0 ? 1 : 0;
}

static int open_node(const char *path)
{
    int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    return fd;
}

int touch_open(struct TouchDev *td, const char *forced, int sw, int sh,
               int swap_req, int flip_x, int flip_y, int grab,
               char *err, size_t errlen)
{
    glob_t g;
    size_t i;
    int best = -1, best_score = -1;
    char best_path[64] = "";
    int fd = -1;
    char names[256] = "";

    memset(td, 0, sizeof(*td));
    td->fd = -1;
    td->sw = sw;
    td->sh = sh;
    td->primary = -1;
    td->info.swap = swap_req;
    td->info.flip_x = flip_x;
    td->info.flip_y = flip_y;
    td->cur_slot = 0;

    if (forced && forced[0]) {
        fd = open_node(forced);
        if (fd < 0) {
            snprintf(err, errlen, "%s: %s", forced, strerror(errno));
            return -1;
        }
        snprintf(best_path, sizeof(best_path), "%s", forced);
    } else if (glob("/dev/input/event*", 0, NULL, &g) == 0) {
        for (i = 0; i < g.gl_pathc; i++) {
            int score = 0, cls;
            int tfd = open_node(g.gl_pathv[i]);
            if (tfd < 0)
                continue;
            cls = classify_node(tfd, &score);
            if (cls == 1) {
                char nm[80] = "";
                ioctl(tfd, EVIOCGNAME(sizeof(nm) - 1), nm);
                if (strlen(names) < sizeof(names) - 80) {
                    strncat(names, g.gl_pathv[i], sizeof(names) - strlen(names) - 1);
                    strncat(names, "=", sizeof(names) - strlen(names) - 1);
                    strncat(names, nm, sizeof(names) - strlen(names) - 1);
                    strncat(names, " ", sizeof(names) - strlen(names) - 1);
                }
                if (score > best_score) {
                    if (fd >= 0)
                        close(fd);
                    fd = tfd;
                    tfd = -1;
                    best_score = score;
                    best = (int)i;
                    snprintf(best_path, sizeof(best_path), "%s", g.gl_pathv[i]);
                }
            }
            if (tfd >= 0)
                close(tfd);
        }
        globfree(&g);
        (void)best;
        if (fd < 0) {
            snprintf(err, errlen,
                     "no touchscreen under /dev/input (%s)",
                     names[0] ? names : "no ABS_MT/ABS touch candidates");
            return -1;
        }
    } else {
        snprintf(err, errlen, "/dev/input: %s", strerror(errno));
        return -1;
    }

    /* classify_node was already called for discovered nodes, but geometry
     * still needs to be read for either discovery path. */
    fill_geometry(td, fd);
    td->fd = fd;
    snprintf(td->path, sizeof(td->path), "%s", best_path);
    ioctl(fd, EVIOCGNAME(sizeof(td->name) - 1), td->name);
    td->name[sizeof(td->name) - 1] = 0;
    td->info.swap = swap_req < 0 ? td->info.auto_swap : (swap_req ? 1 : 0);
    fill_geometry(td, fd);

    if (grab) {
        if (ioctl(fd, EVIOCGRAB, 1) != 0)
            fprintf(stderr, "fbdesk: EVIOCGRAB %s: %s (continuing)\n",
                    td->path, strerror(errno));
    }
    return 0;
}

static void map_point(const struct TouchDev *td, int rx, int ry, int *x, int *y)
{
    const struct TouchInfo *ti = &td->info;
    long nx = (long)(rx - (int)ti->xmin) * 65535L / ti->x_range;
    long ny = (long)(ry - (int)ti->ymin) * 65535L / ti->y_range;
    long t;

    if (nx < 0) nx = 0;
    if (nx > 65535) nx = 65535;
    if (ny < 0) ny = 0;
    if (ny > 65535) ny = 65535;
    if (ti->swap) {
        t = nx;
        nx = ny;
        ny = t;
    }
    if (ti->flip_x)
        nx = 65535 - nx;
    if (ti->flip_y)
        ny = 65535 - ny;
    *x = (int)((nx * (td->sw - 1) + 32767) / 65535);
    *y = (int)((ny * (td->sh - 1) + 32767) / 65535);
}

static void emit(struct TouchEvent *out, int *n, int max, int type, int x, int y)
{
    if (*n < max) {
        out[*n].type = type;
        out[*n].x = x;
        out[*n].y = y;
        (*n)++;
    }
}

static int pick_primary(const struct TouchDev *td)
{
    int i;
    for (i = 0; i < TOUCH_MAX_SLOTS; i++)
        if (td->slots[i].active)
            return i;
    return -1;
}

static void finish_frame(struct TouchDev *td, struct TouchEvent *out, int *n,
                         int max)
{
    int np = pick_primary(td);
    int mx, my;

    if (np < 0) {
        if (td->primary >= 0)
            emit(out, n, max, TOUCH_UP, td->px, td->py);
        td->primary = -1;
        return;
    }
    map_point(td, td->slots[np].x, td->slots[np].y, &mx, &my);
    if (td->primary < 0) {
        td->primary = np;
        td->px = mx;
        td->py = my;
        emit(out, n, max, TOUCH_DOWN, mx, my);
    } else if (td->primary != np) {
        emit(out, n, max, TOUCH_UP, td->px, td->py);
        td->primary = np;
        td->px = mx;
        td->py = my;
        emit(out, n, max, TOUCH_DOWN, mx, my);
    } else if (mx != td->px || my != td->py) {
        td->px = mx;
        td->py = my;
        emit(out, n, max, TOUCH_MOVE, mx, my);
    }
}

static void clear_contacts(struct TouchDev *td)
{
    int i;
    for (i = 0; i < TOUCH_MAX_SLOTS; i++) {
        td->slots[i].active = 0;
        td->frame[i].active = 0;
    }
    td->frame_n = 0;
    td->cur_has_xy = 0;
    td->cur_released = 0;
}

static void process_abs(struct TouchDev *td, const struct input_event *ev)
{
    int code = ev->code, val = ev->value;
    int slot = td->cur_slot;
    int s;

    if (slot < 0 || slot >= TOUCH_MAX_SLOTS)
        slot = td->cur_slot = 0;
    if (td->has_mt) {
        if (!td->has_slot) {
            /* protocol A: accumulate one contact until SYN_MT_REPORT */
            if (code == ABS_MT_TRACKING_ID) {
                td->cur_released = val < 0;
            } else if (code == ABS_MT_POSITION_X) {
                td->cur_x = val;
                td->cur_has_xy = 1;
            } else if (code == ABS_MT_POSITION_Y) {
                td->cur_y = val;
                td->cur_has_xy = 1;
            }
            return;
        }
        if (code == ABS_MT_SLOT) {
            td->cur_slot = val < 0 ? 0 :
                           (val >= TOUCH_MAX_SLOTS ? TOUCH_MAX_SLOTS - 1 : val);
        } else if (code == ABS_MT_TRACKING_ID) {
            td->slots[slot].active = val >= 0;
        } else if (code == ABS_MT_POSITION_X) {
            td->slots[slot].x = val;
        } else if (code == ABS_MT_POSITION_Y) {
            td->slots[slot].y = val;
        }
        return;
    }
    /* single-touch fallback: ABS_X / ABS_Y + BTN_TOUCH */
    if (code == ABS_X)
        td->slots[0].x = val;
    else if (code == ABS_Y)
        td->slots[0].y = val;
    (void)s;
}

static void process_key(struct TouchDev *td, const struct input_event *ev)
{
    if (ev->code == BTN_TOUCH) {
        if (!td->has_mt) {
            td->slots[0].active = ev->value != 0;
        } else if (td->protocol_b && !td->has_tracking) {
            td->slots[td->cur_slot].active = ev->value != 0;
        }
    }
}

int touch_read(struct TouchDev *td, struct TouchEvent *out, int max)
{
    struct input_event evs[16];
    int n = 0, i;
    struct input_event *ev;
    ssize_t r, bytes;
    size_t want;

    if (td->fd < 0 || max <= 0)
        return 0;
    want = sizeof(evs);
    if ((size_t)max * sizeof(struct input_event) < want)
        want = (size_t)max * sizeof(struct input_event);
    for (;;) {
        r = read(td->fd, evs, want);
        if (r < 0 && errno == EINTR)
            continue;
        break;
    }
    if (r <= 0)
        return 0;
    bytes = r / (ssize_t)sizeof(struct input_event);
    for (i = 0; i < (int)bytes; i++) {
        ev = &evs[i];
        if (ev->type == EV_ABS) {
            process_abs(td, ev);
        } else if (ev->type == EV_KEY) {
            process_key(td, ev);
        } else if (ev->type == EV_SYN) {
            if (ev->code == SYN_MT_REPORT) {
                if (td->has_mt && !td->has_slot) {
                    if (td->cur_has_xy && !td->cur_released &&
                        td->frame_n < TOUCH_MAX_SLOTS) {
                        td->frame[td->frame_n].active = 1;
                        td->frame[td->frame_n].x = td->cur_x;
                        td->frame[td->frame_n].y = td->cur_y;
                        td->frame_n++;
                    }
                    td->cur_has_xy = 0;
                    td->cur_released = 0;
                }
            } else if (ev->code == SYN_REPORT) {
                if (td->has_mt && !td->has_slot) {
                    int k;
                    if (td->cur_has_xy && !td->cur_released) {
                        if (td->frame_n < TOUCH_MAX_SLOTS) {
                            td->frame[td->frame_n].active = 1;
                            td->frame[td->frame_n].x = td->cur_x;
                            td->frame[td->frame_n].y = td->cur_y;
                            td->frame_n++;
                        }
                        td->cur_has_xy = 0;
                    }
                    td->cur_released = 0;
                    for (k = 0; k < TOUCH_MAX_SLOTS; k++) {
                        if (k < td->frame_n) {
                            td->slots[k].active = 1;
                            td->slots[k].x = td->frame[k].x;
                            td->slots[k].y = td->frame[k].y;
                        } else {
                            td->slots[k].active = 0;
                        }
                        td->frame[k].active = 0;
                    }
                    td->frame_n = 0;
                }
                finish_frame(td, out, &n, max);
            } else if (ev->code == SYN_DROPPED) {
                clear_contacts(td);
                if (td->primary >= 0) {
                    emit(out, &n, max, TOUCH_UP, td->px, td->py);
                    td->primary = -1;
                }
            }
        }
    }
    return n;
}

void touch_close(struct TouchDev *td)
{
    if (td->fd >= 0) {
        ioctl(td->fd, EVIOCGRAB, 0);
        close(td->fd);
    }
    memset(td, 0, sizeof(*td));
    td->fd = -1;
    td->primary = -1;
}

static void print_flags(void *out, const char *label,
                        const unsigned char *bits, const int *codes,
                        const char *const *names, int n)
{
    FILE *f = out;
    int i, first = 1;

    fprintf(f, "    %-8s", label);
    for (i = 0; i < n; i++) {
        if (test_bit(bits, codes[i])) {
            fprintf(f, "%s%s", first ? "" : "|", names[i]);
            first = 0;
        }
    }
    if (first)
        fprintf(f, "-");
    fprintf(f, "\n");
}

int power_key_open(struct PowerKey *pk, const char *forced, int grab,
                   char *err, size_t errlen)
{
    glob_t g;
    size_t i;
    int fd = -1;
    char path[64] = "";

    memset(pk, 0, sizeof(*pk));
    pk->fd = -1;
    if (forced) {
        fd = open_node(forced);
        if (fd < 0) {
            snprintf(err, errlen, "%s: %s", forced, strerror(errno));
            return -1;
        }
        snprintf(path, sizeof(path), "%s", forced);
    } else if (glob("/dev/input/event*", 0, NULL, &g) == 0) {
        for (i = 0; i < g.gl_pathc; i++) {
            unsigned char keybits[(KEY_MAX / 8) + 1];
            int f;

            memset(keybits, 0, sizeof(keybits));
            f = open_node(g.gl_pathv[i]);
            if (f < 0)
                continue;
            if (ioctl(f, EVIOCGBIT(EV_KEY, sizeof(keybits)), keybits) >= 0 &&
                test_bit(keybits, KEY_POWER)) {
                fd = f;
                snprintf(path, sizeof(path), "%.63s", g.gl_pathv[i]);
                break;
            }
            close(f);
        }
        globfree(&g);
    }
    if (fd < 0) {
        snprintf(err, errlen, "no input device with KEY_POWER");
        return -1;
    }
    if (ioctl(fd, EVIOCGNAME(sizeof(pk->name) - 1), pk->name) < 0)
        pk->name[0] = 0;
    pk->name[sizeof(pk->name) - 1] = 0;
    if (grab) {
        if (ioctl(fd, EVIOCGRAB, 1) == 0)
            pk->grabbed = 1;
        else
            fprintf(stderr, "fbdesk: power key EVIOCGRAB %s: %s (continuing)\n",
                    path, strerror(errno));
    }
    pk->fd = fd;
    snprintf(pk->path, sizeof(pk->path), "%s", path);
    return 0;
}

static long long power_mono_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int power_key_read(struct PowerKey *pk)
{
    int result = POWER_KEY_NONE;

    if (pk->fd < 0)
        return POWER_KEY_NONE;
    for (;;) {
        struct input_event evs[16];
        ssize_t r, bytes;
        int i;

        r = read(pk->fd, evs, sizeof(evs));
        if (r < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (r == 0)
            break;
        bytes = r / (ssize_t)sizeof(struct input_event);
        for (i = 0; i < (int)bytes; i++) {
            if (evs[i].type == EV_KEY && evs[i].code == KEY_POWER) {
                if (evs[i].value == 1) {
                    if (!pk->pressed) {
                        pk->press_ms = power_mono_ms();
                        pk->long_fired = 0;
                    }
                    pk->pressed = 1;
                } else if (evs[i].value == 0 && pk->pressed) {
                    long long held = power_mono_ms() - pk->press_ms;
                    pk->pressed = 0;
                    /* Short press acts on release.  If the 3-second timer is
                     * late, still classify a held release as long. */
                    if (held >= 3000 && !pk->long_fired) {
                        pk->long_fired = 1;
                        result = POWER_KEY_LONG;
                    } else if (held < 3000 && !pk->long_fired) {
                        result = POWER_KEY_SHORT;
                    }
                    pk->long_fired = 0;
                }
            }
        }
        if (r < (ssize_t)sizeof(evs))
            break;
    }
    return result;
}

int power_key_check_long(struct PowerKey *pk)
{
    if (pk->fd < 0 || !pk->pressed || pk->long_fired)
        return 0;
    if (power_mono_ms() - pk->press_ms < 3000)
        return 0;
    pk->long_fired = 1;
    return 1;
}

int power_key_remaining_ms(const struct PowerKey *pk)
{
    long long elapsed;

    if (pk->fd < 0 || !pk->pressed || pk->long_fired)
        return -1;
    elapsed = power_mono_ms() - pk->press_ms;
    if (elapsed >= 3000)
        return 0;
    return (int)(3000 - elapsed);
}

void power_key_close(struct PowerKey *pk)
{
    if (pk->fd >= 0) {
        if (pk->grabbed)
            ioctl(pk->fd, EVIOCGRAB, 0);
        close(pk->fd);
    }
    memset(pk, 0, sizeof(*pk));
    pk->fd = -1;
}

void touch_scan_report(void *out)
{
    FILE *f = out;
    glob_t g;
    size_t i;

    if (glob("/dev/input/event*", 0, NULL, &g) != 0) {
        fprintf(f, "no /dev/input/event* nodes: %s\n", strerror(errno));
        return;
    }
    for (i = 0; i < g.gl_pathc; i++) {
        const char *path = g.gl_pathv[i];
        unsigned char evbits[(EV_MAX / 8) + 1];
        unsigned char absbits[(ABS_MAX / 8) + 1];
        unsigned char keybits[(KEY_MAX / 8) + 1];
        unsigned char propbits[(INPUT_PROP_MAX / 8) + 1];
        struct input_absinfo ai;
        char name[80] = "";
        int fd, score = 0, cls;
        static const int ev_codes[] = { EV_SYN, EV_KEY, EV_REL, EV_ABS,
                                        EV_MSC, EV_SW, EV_LED, EV_SND, EV_REP };
        static const char *const ev_names[] = { "SYN", "KEY", "REL", "ABS",
                                                "MSC", "SW", "LED", "SND", "REP" };
        static const int abs_codes[] = { ABS_X, ABS_Y, ABS_PRESSURE,
                                         ABS_MT_SLOT, ABS_MT_POSITION_X,
                                         ABS_MT_POSITION_Y, ABS_MT_TRACKING_ID,
                                         ABS_MT_TOUCH_MAJOR, ABS_MT_TOUCH_MINOR,
                                         ABS_MT_PRESSURE, ABS_MT_TOOL_TYPE };
        static const char *const abs_names[] = { "X", "Y", "PRESSURE",
                                                 "MT_SLOT", "MT_X", "MT_Y",
                                                 "MT_TRACKING_ID", "MT_TOUCH_MAJOR",
                                                 "MT_TOUCH_MINOR", "MT_PRESSURE",
                                                 "MT_TOOL_TYPE" };
        static const int prop_codes[] = { INPUT_PROP_POINTER, INPUT_PROP_DIRECT,
                                          INPUT_PROP_BUTTONPAD, INPUT_PROP_SEMI_MT,
                                          INPUT_PROP_TOPBUTTONPAD,
                                          INPUT_PROP_POINTING_STICK,
                                          INPUT_PROP_ACCELEROMETER };
        static const char *const prop_names[] = { "POINTER", "DIRECT",
                                                  "BUTTONPAD", "SEMI_MT",
                                                  "TOPBUTTONPAD", "POINTING_STICK",
                                                  "ACCELEROMETER" };

        memset(evbits, 0, sizeof(evbits));
        memset(absbits, 0, sizeof(absbits));
        memset(keybits, 0, sizeof(keybits));
        memset(propbits, 0, sizeof(propbits));
        fd = open_node(path);
        fprintf(f, "%s\n", path);
        if (fd < 0) {
            fprintf(f, "    open failed: %s\n", strerror(errno));
            continue;
        }
        memset(name, 0, sizeof(name));
        if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) < 0)
            snprintf(name, sizeof(name), "(EVIOCGNAME failed: %s)", strerror(errno));
        fprintf(f, "    name    %s\n", name);
        if (ioctl(fd, EVIOCGBIT(0, sizeof(evbits)), evbits) < 0)
            fprintf(f, "    EVIOCGBIT(0) failed: %s\n", strerror(errno));
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(absbits)), absbits);
        ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybits)), keybits);
        ioctl(fd, EVIOCGPROP(sizeof(propbits)), propbits);
        print_flags(f, "EV", evbits, ev_codes, ev_names,
                    (int)(sizeof(ev_codes) / sizeof(ev_codes[0])));
        print_flags(f, "ABS", absbits, abs_codes, abs_names,
                    (int)(sizeof(abs_codes) / sizeof(abs_codes[0])));
        print_flags(f, "PROP", propbits, prop_codes, prop_names,
                    (int)(sizeof(prop_codes) / sizeof(prop_codes[0])));
        fprintf(f, "    BTN_TOUCH=%d BTN_LEFT=%d keyword=%d\n",
                test_bit(keybits, BTN_TOUCH), test_bit(keybits, BTN_LEFT),
                name_is_touch(name));
        cls = classify_node(fd, &score);
        fprintf(f, "    classify=%s score=%d\n",
                cls == 1 ? "CANDIDATE" : cls == 0 ? "rejected" : "ioctl error",
                score);
        if (test_bit(absbits, ABS_MT_POSITION_X)) {
            if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &ai) == 0)
                fprintf(f, "    EVIOCGABS(MT_X): min=%d max=%d value=%d\n",
                        ai.minimum, ai.maximum, ai.value);
            if (test_bit(absbits, ABS_MT_POSITION_Y) &&
                ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &ai) == 0)
                fprintf(f, "    EVIOCGABS(MT_Y): min=%d max=%d value=%d\n",
                        ai.minimum, ai.maximum, ai.value);
        } else if (test_bit(absbits, ABS_X)) {
            if (ioctl(fd, EVIOCGABS(ABS_X), &ai) == 0)
                fprintf(f, "    EVIOCGABS(X): min=%d max=%d value=%d\n",
                        ai.minimum, ai.maximum, ai.value);
            if (test_bit(absbits, ABS_Y) &&
                ioctl(fd, EVIOCGABS(ABS_Y), &ai) == 0)
                fprintf(f, "    EVIOCGABS(Y): min=%d max=%d value=%d\n",
                        ai.minimum, ai.maximum, ai.value);
        }
        close(fd);
    }
    globfree(&g);
}
