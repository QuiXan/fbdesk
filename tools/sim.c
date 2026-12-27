/*
 * x86 simulator/test driver for fbdesk.  It links the real UI, terminal,
 * pty and drawing code, replaces the framebuffer with an RGB888 canvas and
 * reads simple commands from a script (stdin or a file).
 *
 * Commands:
 *   open-term | open-settings | back | toggle-kb
 *   tap X Y | down X Y | move X Y | up | swipe X1 Y1 X2 Y2
 *   key LABEL | type TEXT | brightness N | lang 0|1 | wait MS | idle SECONDS
 *   state | shot FILE | quit
 */
#define _GNU_SOURCE
#include "../src/ui.h"
#include "../src/theme.h"
#include "../src/lang.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

struct Sim {
    int w, h;
    struct Ui ui;
    uint8_t *pixels;
    struct Gfx gfx;
};

static int sim_render(struct Sim *s)
{
    int changed = ui_tick(&s->ui, time(NULL));
    struct Rect dr;

    if (ui_get_dirty(&s->ui, &dr)) {
        gfx_set_clip(&s->gfx, dr.x, dr.y, dr.w, dr.h);
        ui_render(&s->ui, &s->gfx);
        gfx_set_clip(&s->gfx, 0, 0, s->gfx.w, s->gfx.h);
        ui_clear_dirty(&s->ui);
    }
    return changed;
}

static int write_ppm(struct Sim *s, const char *path)
{
    FILE *f = fopen(path, "wb");
    int y;

    if (!f) {
        fprintf(stderr, "sim: %s: %s\n", path, strerror(errno));
        return -1;
    }
    fprintf(f, "P6\n%d %d\n255\n", s->w, s->h);
    for (y = 0; y < s->h; y++) {
        int x;
        const uint8_t *row = s->pixels + (size_t)y * s->gfx.stride;
        for (x = 0; x < s->w; x++)
            fwrite(row + (size_t)x * 4, 1, 3, f);
    }
    fclose(f);
    return 0;
}

static void sim_tap(struct Sim *s, int x, int y)
{
    ui_touch_down(&s->ui, x, y);
    ui_touch_up(&s->ui, x, y);
    sim_render(s);
}

/* Drag the lock-screen knob from the left end to the right end. */
static void sim_unlock(struct Sim *s)
{
    int th, travel, y, x1, x2, i;

    sim_render(s);
    if (s->ui.screen != SCR_LOCK)
        return;
    th = s->ui.lock_track_h;
    travel = s->ui.lock_track_w - th;
    y = s->ui.lock_track_y + th / 2;
    x1 = s->ui.lock_track_x + th / 2;
    x2 = s->ui.lock_track_x + travel + th / 2;
    ui_touch_down(&s->ui, x1, y);
    for (i = 1; i <= 10; i++)
        ui_touch_move(&s->ui, x1 + (x2 - x1) * i / 10, y);
    ui_touch_up(&s->ui, x2, y);
    sim_render(s);
}

static int key_center(struct Sim *s, const char *label, int *x, int *y)
{
    int i;

    sim_render(s);
    if (strcmp(label, "space") == 0)
        label = " ";
    for (i = 0; i < s->ui.key_count; i++) {
        if (s->ui.key_rects[i].def &&
            strcmp(s->ui.key_rects[i].def->label, label) == 0) {
            *x = s->ui.key_rects[i].r.x + s->ui.key_rects[i].r.w / 2;
            *y = s->ui.key_rects[i].r.y + s->ui.key_rects[i].r.h / 2;
            return 0;
        }
    }
    return -1;
}

static int sim_tap_key(struct Sim *s, const char *label)
{
    int x, y;

    if (key_center(s, label, &x, &y) != 0) {
        fprintf(stderr, "sim: key not found: '%s' (page %d, kb %d)\n",
                label, s->ui.kb_page, s->ui.kb_visible);
        return -1;
    }
    sim_tap(s, x, y);
    return 0;
}

static int ensure_page(struct Sim *s, int page)
{
    if (s->ui.kb_page == page)
        return 0;
    return sim_tap_key(s, page ? "?123" : "abc");
}

static int find_key_label(struct Sim *s, const char *label)
{
    int i;
    sim_render(s);
    for (i = 0; i < s->ui.key_count; i++) {
        if (s->ui.key_rects[i].def &&
            strcmp(s->ui.key_rects[i].def->label, label) == 0)
            return 0;
    }
    return -1;
}

static int sim_type_char(struct Sim *s, char c)
{
    char label[2] = { c, 0 };

    if (c == '\n') {
        return sim_tap_key(s, "enter");
    }
    if (c == '\t') {
        if (ensure_page(s, 1) != 0)
            return -1;
        return sim_tap_key(s, "tab");
    }
    if (isupper((unsigned char)c)) {
        if (ensure_page(s, 0) != 0)
            return -1;
        if (sim_tap_key(s, "shift") != 0)
            return -1;
        label[0] = (char)tolower((unsigned char)c);
        return sim_tap_key(s, label);
    }
    if (islower((unsigned char)c) || isdigit((unsigned char)c) ||
        c == ' ' || c == '.' || c == '/') {
        if (ensure_page(s, 0) != 0)
            return -1;
        return sim_tap_key(s, label);
    }
    if (ensure_page(s, 1) != 0)
        return -1;
    if (find_key_label(s, label) != 0) {
        fprintf(stderr, "sim: no key for character '%c'\n", c);
        return -1;
    }
    return sim_tap_key(s, label);
}

static int sim_type_text(struct Sim *s, const char *text)
{
    const char *p = text;

    while (*p) {
        char c;
        if (*p == '\\') {
            p++;
            if (*p == 'n') c = '\n';
            else if (*p == 't') c = '\t';
            else if (*p == 's') c = ' ';
            else c = *p ? *p : '\\';
            if (*p)
                p++;
        } else {
            c = *p++;
        }
        if (sim_type_char(s, c) != 0)
            return -1;
    }
    return 0;
}

static long long sim_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void sim_wait(struct Sim *s, int ms)
{
    struct timespec start, now;
    long elapsed;

    clock_gettime(CLOCK_MONOTONIC, &start);
    do {
        usleep(5000);
        ui_term_pump(&s->ui);
        ui_tick(&s->ui, time(NULL));
        clock_gettime(CLOCK_MONOTONIC, &now);
        elapsed = (now.tv_sec - start.tv_sec) * 1000 +
                  (now.tv_nsec - start.tv_nsec) / 1000000;
    } while (elapsed < ms);
    sim_render(s);
}

static void sim_swipe(struct Sim *s, int x1, int y1, int x2, int y2)
{
    int i, steps = 20;

    ui_touch_down(&s->ui, x1, y1);
    for (i = 1; i <= steps; i++) {
        int x = x1 + (x2 - x1) * i / steps;
        int y = y1 + (y2 - y1) * i / steps;
        ui_touch_move(&s->ui, x, y);
        usleep(5000);
    }
    ui_touch_up(&s->ui, x2, y2);
    sim_render(s);
}

static void make_fake_sysfs(struct Sim *s)
{
    struct stat st;
    FILE *f;
    const char *bat = "/tmp/fbdesk-sim-bat";
    const char *bright = "/tmp/fbdesk-sim-bright/brightness";
    char p[256];

    mkdir("/tmp/fbdesk-sim-bright", 0777);
    f = fopen(bright, "w");
    if (f) {
        fputs("70\n", f);
        fclose(f);
    }
    mkdir(bat, 0777);
    snprintf(p, sizeof(p), "%s/capacity", bat);
    f = fopen(p, "w");
    if (f) { fputs("87\n", f); fclose(f); }
    snprintf(p, sizeof(p), "%s/status", bat);
    f = fopen(p, "w");
    if (f) { fputs("Discharging\n", f); fclose(f); }
    snprintf(p, sizeof(p), "%s/present", bat);
    f = fopen(p, "w");
    if (f) { fputs("1\n", f); fclose(f); }
    (void)st;

    s->ui.sys.bright.available = 1;
    s->ui.sys.bright.max = 100;
    s->ui.sys.bright.cur = 70;
    s->ui.sys.bright.raw = 70;
    snprintf(s->ui.sys.bright.path, sizeof(s->ui.sys.bright.path),
             "%s", bright);
    snprintf(s->ui.sys.bat.dir, sizeof(s->ui.sys.bat.dir), "%s", bat);
    s->ui.sys.bat.present = 1;
    s->ui.sys.bat.percent = 87;
    snprintf(s->ui.sys.bat.status, sizeof(s->ui.sys.bat.status), "Discharging");
    s->ui.sys.has_ip = 1;
    snprintf(s->ui.sys.ifname, sizeof(s->ui.sys.ifname), "wlan0");
    snprintf(s->ui.sys.ip, sizeof(s->ui.sys.ip), "192.168.1.23");
    s->ui.last_net_check = time(NULL) + 3600;
    s->ui.last_bat_check = time(NULL) + 3600;
}

static int handle_command(struct Sim *s, char *line)
{
    char cmd[32];
    char *rest;
    int x, y, a, b, c, d, ms;
    char label[256];

    rest = line;
    while (*rest == ' ' || *rest == '\t')
        rest++;
    if (!*rest || *rest == '#')
        return 0;
    if (sscanf(rest, "%31s", cmd) != 1)
        return 0;
    rest += strlen(cmd);
    while (*rest == ' ' || *rest == '\t')
        rest++;

    if (strcmp(cmd, "tap") == 0) {
        if (sscanf(rest, "%d %d", &x, &y) != 2)
            return -1;
        sim_tap(s, x, y);
    } else if (strcmp(cmd, "down") == 0) {
        if (sscanf(rest, "%d %d", &x, &y) != 2)
            return -1;
        ui_touch_down(&s->ui, x, y);
        sim_render(s);
    } else if (strcmp(cmd, "move") == 0) {
        if (sscanf(rest, "%d %d", &x, &y) != 2)
            return -1;
        ui_touch_move(&s->ui, x, y);
        sim_render(s);
    } else if (strcmp(cmd, "up") == 0) {
        ui_touch_up(&s->ui, 0, 0);
        sim_render(s);
    } else if (strcmp(cmd, "swipe") == 0) {
        if (sscanf(rest, "%d %d %d %d", &a, &b, &c, &d) != 4)
            return -1;
        sim_swipe(s, a, b, c, d);
    } else if (strcmp(cmd, "key") == 0) {
        snprintf(label, sizeof(label), "%s", rest);
        if (sim_tap_key(s, label) != 0)
            return -1;
    } else if (strcmp(cmd, "slide") == 0) {
        char k1[32], k2[32];
        int x2 = 0, y2 = 0;
        if (sscanf(rest, "%31s %31s", k1, k2) != 2)
            return -1;
        if (key_center(s, k1, &x, &y) != 0 ||
            key_center(s, k2, &x2, &y2) != 0) {
            fprintf(stderr, "sim: slide key not found\n");
            return -1;
        }
        ui_touch_down(&s->ui, x, y);
        ui_touch_move(&s->ui, x2, y2);
        ui_touch_up(&s->ui, x2, y2);
        sim_render(s);
    } else if (strcmp(cmd, "type") == 0) {
        if (sim_type_text(s, rest) != 0)
            return -1;
    } else if (strcmp(cmd, "wait") == 0) {
        if (sscanf(rest, "%d", &ms) != 1)
            return -1;
        sim_wait(s, ms);
    } else if (strcmp(cmd, "idle") == 0) {
        if (sscanf(rest, "%d", &a) != 1)
            return -1;
        s->ui.last_activity_ms = sim_now_ms() - (long long)a * 1000;
        sim_render(s);
    } else if (strcmp(cmd, "lang") == 0) {
        if (sscanf(rest, "%d", &a) != 1 || a < 0 || a > 1)
            return -1;
        lang_set(a ? LANG_ZH_CN : LANG_EN);
        ui_mark_all(&s->ui);
        sim_render(s);
    } else if (strcmp(cmd, "persist") == 0) {
        s->ui.persist = 1;
    } else if (strcmp(cmd, "power-menu") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.batt_rect.x + s->ui.batt_rect.w / 2,
                s->ui.batt_rect.y + s->ui.batt_rect.h / 2);
    } else if (strcmp(cmd, "pwr-btn") == 0) {
        if (sscanf(rest, "%d", &a) != 1 || a < 0 || a > 3)
            return -1;
        sim_render(s);
        sim_tap(s, s->ui.pwr_btn[a].x + s->ui.pwr_btn[a].w / 2,
                s->ui.pwr_btn[a].y + s->ui.pwr_btn[a].h / 2);
    } else if (strcmp(cmd, "pwr-ok") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.pwr_ok.x + s->ui.pwr_ok.w / 2,
                s->ui.pwr_ok.y + s->ui.pwr_ok.h / 2);
    } else if (strcmp(cmd, "pwr-cancel") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.pwr_cancel.x + s->ui.pwr_cancel.w / 2,
                s->ui.pwr_cancel.y + s->ui.pwr_cancel.h / 2);
    } else if (strcmp(cmd, "lock-switch") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.lock_switch_rect.x + s->ui.lock_switch_rect.w / 2,
                s->ui.lock_switch_rect.y + s->ui.lock_switch_rect.h / 2);
    } else if (strcmp(cmd, "tab-add") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.tab_add_rect.x + s->ui.tab_add_rect.w / 2,
                s->ui.tab_add_rect.y + s->ui.tab_add_rect.h / 2);
    } else if (strcmp(cmd, "tab") == 0) {
        int n;
        if (sscanf(rest, "%d", &n) != 1 || n < 1 || n > s->ui.tab_count)
            return -1;
        sim_render(s);
        sim_tap(s, s->ui.tab_rect[n - 1].x + s->ui.tab_rect[n - 1].w / 2,
                s->ui.tab_rect[n - 1].y + s->ui.tab_rect[n - 1].h / 2);
    } else if (strcmp(cmd, "tab-close") == 0) {
        int n;
        if (sscanf(rest, "%d", &n) != 1 || n < 1 || n > s->ui.tab_count)
            return -1;
        sim_render(s);
        sim_tap(s, s->ui.tab_close_rect[n - 1].x +
                s->ui.tab_close_rect[n - 1].w / 2,
                s->ui.tab_close_rect[n - 1].y +
                s->ui.tab_close_rect[n - 1].h / 2);
    } else if (strcmp(cmd, "tab-ok") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.tab_confirm_ok.x + s->ui.tab_confirm_ok.w / 2,
                s->ui.tab_confirm_ok.y + s->ui.tab_confirm_ok.h / 2);
    } else if (strcmp(cmd, "tab-cancel") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.tab_confirm_cancel.x +
                s->ui.tab_confirm_cancel.w / 2,
                s->ui.tab_confirm_cancel.y +
                s->ui.tab_confirm_cancel.h / 2);
    } else if (strcmp(cmd, "bar-minus") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.bar_minus_rect.x + s->ui.bar_minus_rect.w / 2,
                s->ui.bar_minus_rect.y + s->ui.bar_minus_rect.h / 2);
    } else if (strcmp(cmd, "bar-plus") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.bar_plus_rect.x + s->ui.bar_plus_rect.w / 2,
                s->ui.bar_plus_rect.y + s->ui.bar_plus_rect.h / 2);
    } else if (strcmp(cmd, "margin-left-set") == 0 ||
               strcmp(cmd, "margin-right-set") == 0) {
        int n, th = 24 * s->ui.u;
        int span = s->ui.margin_slider_x1 - s->ui.margin_slider_x0;
        int half;
        if (sscanf(rest, "%d", &n) != 1)
            return -1;
        if (n < 0)
            n = 0;
        if (n > 15)
            n = 15;
        if (span <= th)
            return -1;
        half = (span - th) / 2;
        sim_render(s);
        if (cmd[7] == 'l')
            sim_tap(s, s->ui.margin_slider_x0 + half * n / 15 + th / 2,
                    s->ui.margin_slider_rect.y + s->ui.margin_slider_rect.h / 2);
        else
            sim_tap(s, s->ui.margin_slider_x1 - th - half * n / 15 + th / 2,
                    s->ui.margin_slider_rect.y + s->ui.margin_slider_rect.h / 2);
    } else if (strcmp(cmd, "bar-set") == 0) {
        int n;
        if (sscanf(rest, "%d", &n) != 1)
            return -1;
        if (n < 4)
            n = 4;
        if (n > 10)
            n = 10;
        sim_render(s);
        sim_tap(s, s->ui.bar_slider_x0 +
                (s->ui.bar_slider_x1 - 1 - s->ui.bar_slider_x0) * (n - 4) / 6,
                s->ui.bar_slider_rect.y + s->ui.bar_slider_rect.h / 2);
    } else if (strcmp(cmd, "reinit-same") == 0) {
        struct UiHwInfo hw = s->ui.hw;
        ui_reinit_preserving_term(&s->ui, s->ui.w, s->ui.h, &hw);
        sim_render(s);
    } else if (strcmp(cmd, "state") == 0) {
        static const char *const sn[] = { "HOME", "TERM", "SETTINGS", "LOCK" };
        printf("state screen=%s screen_off=%d kb_page=%d lock_progress=%d "
               "cursor_on=%d bright=%d raw=%d/%d timeout=%d dimmed=%d "
               "calib=%d pwr=%d pwr_action=%d hist=%d lockscreen=%d "
               "tabs=%d active_tab=%d barh=%d marginl=%d marginr=%d "
               "setpage=%d accent=%d wifi=%d/%d/%d activity_age_ms=%lld\n",
               sn[s->ui.screen], s->ui.screen_off, s->ui.kb_page,
               s->ui.lock_progress, s->ui.cursor_on, s->ui.sys.bright.cur,
               s->ui.sys.bright.raw, s->ui.sys.bright.max,
               s->ui.off_timeout, s->ui.dimmed, s->ui.calib_requested,
               s->ui.power_menu, s->ui.power_action,
               s->ui.tabs[s->ui.active_tab].hist_view,
               s->ui.lockscreen_enabled, s->ui.tab_count,
               s->ui.active_tab, s->ui.bar_height,
               s->ui.status_margin_left, s->ui.status_margin_right,
               s->ui.settings_page, theme_accent_index(),
               s->ui.wifi_backend, s->ui.wifi_enabled, s->ui.wifi_count,
               sim_now_ms() - s->ui.last_activity_ms);
        fflush(stdout);
    } else if (strcmp(cmd, "shot") == 0) {
        snprintf(label, sizeof(label), "%s", rest);
        sim_render(s);
        return write_ppm(s, label);
    } else if (strcmp(cmd, "unlock") == 0) {
        sim_unlock(s);
    } else if (strcmp(cmd, "open-term") == 0) {
        sim_unlock(s);
        sim_render(s);
        sim_tap(s, s->ui.icon_rect[0].x + s->ui.icon_rect[0].w / 2,
                s->ui.icon_rect[0].y + s->ui.icon_rect[0].w / 2);
    } else if (strcmp(cmd, "open-settings") == 0) {
        sim_unlock(s);
        sim_render(s);
        sim_tap(s, s->ui.icon_rect[1].x + s->ui.icon_rect[1].w / 2,
                s->ui.icon_rect[1].y + s->ui.icon_rect[1].w / 2);
    } else if (strcmp(cmd, "settings-display") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.set_root_display.x +
                s->ui.set_root_display.w / 2,
                s->ui.set_root_display.y +
                s->ui.set_root_display.h / 2);
    } else if (strcmp(cmd, "settings-system") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.set_root_system.x +
                s->ui.set_root_system.w / 2,
                s->ui.set_root_system.y +
                s->ui.set_root_system.h / 2);
    } else if (strcmp(cmd, "theme-plus") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.theme_plus_rect.x + s->ui.theme_plus_rect.w / 2,
                s->ui.theme_plus_rect.y + s->ui.theme_plus_rect.h / 2);
    } else if (strcmp(cmd, "theme-minus") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.theme_minus_rect.x + s->ui.theme_minus_rect.w / 2,
                s->ui.theme_minus_rect.y + s->ui.theme_minus_rect.h / 2);
    } else if (strcmp(cmd, "settings-wifi") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.set_root_wifi.x + s->ui.set_root_wifi.w / 2,
                s->ui.set_root_wifi.y + s->ui.set_root_wifi.h / 2);
    } else if (strcmp(cmd, "wifi-backend") == 0) {
        int n;
        if (sscanf(rest, "%d", &n) != 1 || n < 0 || n >= 3)
            return -1;
        sim_render(s);
        sim_tap(s, s->ui.wifi_backend_rect[n].x +
                s->ui.wifi_backend_rect[n].w / 2,
                s->ui.wifi_backend_rect[n].y +
                s->ui.wifi_backend_rect[n].h / 2);
    } else if (strcmp(cmd, "wifi-net") == 0) {
        int n;
        if (sscanf(rest, "%d", &n) != 1 || n < 1 || n > 24)
            return -1;
        sim_render(s);
        sim_tap(s, s->ui.wifi_net_rect[n - 1].x +
                s->ui.wifi_net_rect[n - 1].w / 2,
                s->ui.wifi_net_rect[n - 1].y +
                s->ui.wifi_net_rect[n - 1].h / 2);
    } else if (strcmp(cmd, "wifi-scan") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.wifi_scan_rect.x + s->ui.wifi_scan_rect.w / 2,
                s->ui.wifi_scan_rect.y + s->ui.wifi_scan_rect.h / 2);
    } else if (strcmp(cmd, "wifi-switch") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.wifi_switch_rect.x + s->ui.wifi_switch_rect.w / 2,
                s->ui.wifi_switch_rect.y + s->ui.wifi_switch_rect.h / 2);
    } else if (strcmp(cmd, "open-calib") == 0) {
        sim_unlock(s);
        sim_render(s);
        sim_tap(s, s->ui.icon_rect[2].x + s->ui.icon_rect[2].w / 2,
                s->ui.icon_rect[2].y + s->ui.icon_rect[2].w / 2);
    } else if (strcmp(cmd, "back") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.back_rect.x + s->ui.back_rect.w / 2,
                s->ui.back_rect.y + s->ui.back_rect.h / 2);
    } else if (strcmp(cmd, "toggle-kb") == 0) {
        sim_render(s);
        sim_tap(s, s->ui.kb_toggle_rect.x + s->ui.kb_toggle_rect.w / 2,
                s->ui.kb_toggle_rect.y + s->ui.kb_toggle_rect.h / 2);
    } else if (strcmp(cmd, "brightness") == 0) {
        if (sscanf(rest, "%d", &a) != 1)
            return -1;
        sim_render(s);
        x = s->ui.slider_x0 +
            (s->ui.slider_x1 - s->ui.slider_x0) * (a < 0 ? 0 : a > 100 ? 100 : a) / 100;
        y = s->ui.slider_rect.y + s->ui.slider_rect.h / 2;
        sim_tap(s, x, y);
    } else if (strcmp(cmd, "quit") == 0) {
        return 1;
    } else if (strcmp(cmd, "render") == 0) {
        sim_render(s);
    } else {
        fprintf(stderr, "sim: unknown command: %s (rest: %s)\n", cmd, rest);
        return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    struct Sim s;
    struct UiHwInfo hw;
    FILE *script = stdin;
    char *line = NULL;
    size_t cap = 0;
    ssize_t len;
    int w = 1080, h = 2310, i;
    int ax = 0, ay = 0, aw = 0, ah = 0;

    memset(&s, 0, sizeof(s));
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--w") == 0 && i + 1 < argc)
            w = atoi(argv[++i]);
        else if (strcmp(argv[i], "--h") == 0 && i + 1 < argc)
            h = atoi(argv[++i]);
        else if (strcmp(argv[i], "--area") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%d,%d,%d,%d", &ax, &ay, &aw, &ah) != 4) {
                fprintf(stderr, "sim: --area wants X,Y,W,H\n");
                return 2;
            }
        } else if (argv[i][0] != '-') {
            script = fopen(argv[i], "r");
            if (!script) {
                fprintf(stderr, "sim: %s: %s\n", argv[i], strerror(errno));
                return 1;
            }
        } else {
            fprintf(stderr, "usage: sim [--w N] [--h N] "
                            "[--area X,Y,W,H] [script]\n");
            return 2;
        }
    }
    if (w < 200 || h < 200 || w > 4096 || h > 4096) {
        fprintf(stderr, "sim: bad size %dx%d\n", w, h);
        return 2;
    }
    if (aw == 0 && ah == 0) {
        ax = ay = 0;
        aw = w;
        ah = h;
    }
    if (ax < 0 || ay < 0 || aw < 100 || ah < 100 ||
        ax + aw > w || ay + ah > h) {
        fprintf(stderr, "sim: bad area %d,%d %dx%d for %dx%d\n",
                ax, ay, aw, ah, w, h);
        return 2;
    }
    s.w = w;
    s.h = h;
    s.pixels = calloc((size_t)w * h * 4, 1);
    if (!s.pixels)
        return 1;
    s.gfx.pixels = s.pixels;
    s.gfx.w = aw;
    s.gfx.h = ah;
    s.gfx.origin_x = ax;
    s.gfx.origin_y = ay;
    s.gfx.stride = w * 4;
    s.gfx.bpp = 32;
    s.gfx.r_off = 0; s.gfx.r_len = 8;
    s.gfx.g_off = 8; s.gfx.g_len = 8;
    s.gfx.b_off = 16; s.gfx.b_len = 8;
    gfx_set_clip(&s.gfx, 0, 0, aw, ah);

    memset(&hw, 0, sizeof(hw));
    hw.fb_w = aw;
    hw.fb_h = ah;
    hw.fb_bpp = 32;
    snprintf(hw.fb_path, sizeof(hw.fb_path), "/dev/fb0");
    snprintf(hw.fb_id, sizeof(hw.fb_id), "simfb");
    hw.touch_present = 1;
    snprintf(hw.touch_path, sizeof(hw.touch_path), "/dev/input/event2");
    snprintf(hw.touch_name, sizeof(hw.touch_name), "huawei,ts_kit");
    snprintf(hw.touch_summary, sizeof(hw.touch_summary),
             "raw %dx%d -> %dx%d, swap=0 flipx=0 flipy=0", w, h, aw, ah);
    ui_init(&s.ui, aw, ah, &hw);
    make_fake_sysfs(&s);

    while ((len = getline(&line, &cap, script)) >= 0) {
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = 0;
        {
            int r = handle_command(&s, line);
            if (r != 0)
                break;
        }
    }
    free(line);
    if (script != stdin)
        fclose(script);
    ui_free(&s.ui);
    free(s.pixels);
    return 0;
}
