#define _GNU_SOURCE
#include "ui.h"
#include "build_config.h"
#include "config.h"
#include "home.h"
#include "keyboard.h"
#include "lang.h"
#include "terminal.h"
#include "ui_kit.h"
#include "theme.h"
#include "ui_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define WAKE_DOUBLE_TAP_MS 500

/* screen-off timeout stops in seconds; 0 means never */
static const int timeout_stops[] = { 30, 60, 180, 300, 600, 1800, 0 };
static const char *const timeout_labels[] = {
    "30s", "1m", "3m", "5m", "10m", "30m", "never"
};
#define TIMEOUT_STOPS 7
static int timeout_index(int sec);

/* Draw one (possibly long) line, wrapping at spaces or, for an overlong
 * single token, at characters.  Returns the next baseline y. */
static size_t utf8_index_next(const char *s, size_t pos, size_t len)
{
    unsigned char c = (unsigned char)s[pos];

    if (c < 0x80)
        return pos + 1;
    if ((c & 0xe0) == 0xc0 && pos + 2 <= len &&
        ((unsigned char)s[pos + 1] & 0xc0) == 0x80)
        return pos + 2;
    if ((c & 0xf0) == 0xe0 && pos + 3 <= len &&
        ((unsigned char)s[pos + 1] & 0xc0) == 0x80 &&
        ((unsigned char)s[pos + 2] & 0xc0) == 0x80)
        return pos + 3;
    if ((c & 0xf8) == 0xf0 && pos + 4 <= len &&
        ((unsigned char)s[pos + 1] & 0xc0) == 0x80 &&
        ((unsigned char)s[pos + 2] & 0xc0) == 0x80 &&
        ((unsigned char)s[pos + 3] & 0xc0) == 0x80)
        return pos + 4;
    return pos + 1;
}

static int draw_wrapped(struct Gfx *g, int x, int y, int maxw, const char *s,
                        int scale, uint32_t color)
{
    char buf[384];
    size_t len = strlen(s), pos = 0;

    while (pos < len) {
        size_t best = pos, i = pos;
        while (i < len) {
            size_t j = i;
            while (j < len && s[j] == ' ')
                j++;
            while (j < len && s[j] != ' ')
                j++;
            if (j == i || j - pos >= sizeof(buf))
                break;
            memcpy(buf, s + pos, j - pos);
            buf[j - pos] = 0;
            if (gfx_text_width(buf, scale) > maxw)
                break;
            best = j;
            i = j;
        }
        if (best == pos) {
            size_t k = pos;
            while (k < len) {
                size_t n = utf8_index_next(s, k, len);
                if (n - pos >= sizeof(buf))
                    break;
                memcpy(buf, s + pos, n - pos);
                buf[n - pos] = 0;
                if (gfx_text_width(buf, scale) > maxw)
                    break;
                k = n;
            }
            best = k;
            if (best <= pos)
                best = utf8_index_next(s, pos, len);
        }
        {
            size_t e = best;
            while (e > pos && s[e - 1] == ' ')
                e--;
            if (e > pos) {
                memcpy(buf, s + pos, e - pos);
                buf[e - pos] = 0;
                gfx_text(g, x, y, buf, scale, color);
            }
        }
        y += 20 * scale;
        pos = best;
        while (pos < len && s[pos] == ' ')
            pos++;
    }
    return y;
}

long long ui_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void ui_mark_dirty(struct Ui *ui, int x, int y, int w, int h)
{
    int x0, y0, x1, y1;

    if (w <= 0 || h <= 0)
        return;
    x0 = max_int(x, 0);
    y0 = max_int(y, 0);
    x1 = min_int(x + w, ui->w);
    y1 = min_int(y + h, ui->h);
    if (x0 >= x1 || y0 >= y1)
        return;
    if (!ui->dirty_valid) {
        ui->dirty.x = x0;
        ui->dirty.y = y0;
        ui->dirty.w = x1 - x0;
        ui->dirty.h = y1 - y0;
        ui->dirty_valid = 1;
        return;
    }
    {
        int dx1 = ui->dirty.x + ui->dirty.w;
        int dy1 = ui->dirty.y + ui->dirty.h;
        int nx0 = min_int(ui->dirty.x, x0);
        int ny0 = min_int(ui->dirty.y, y0);
        int nx1 = max_int(dx1, x1);
        int ny1 = max_int(dy1, y1);
        ui->dirty.x = nx0;
        ui->dirty.y = ny0;
        ui->dirty.w = nx1 - nx0;
        ui->dirty.h = ny1 - ny0;
    }
}

void ui_mark_all(struct Ui *ui)
{
    ui->dirty.x = 0;
    ui->dirty.y = 0;
    ui->dirty.w = ui->w;
    ui->dirty.h = ui->h;
    ui->dirty_valid = 1;
}

int ui_get_dirty(const struct Ui *ui, struct Rect *out)
{
    if (!ui->dirty_valid)
        return 0;
    *out = ui->dirty;
    return 1;
}

void ui_clear_dirty(struct Ui *ui)
{
    ui->dirty_valid = 0;
}

static void mark_lock_slider(struct Ui *ui)
{
    if (ui->lock_track_w <= 0 || ui->lock_track_h <= 0) {
        ui_mark_all(ui);
        return;
    }
    ui_mark_dirty(ui, ui->lock_track_x - 2, ui->lock_track_y - 2,
                  ui->lock_track_w + 4, ui->lock_track_h + 4);
}

static void mark_display_card(struct Ui *ui, int idx)
{
    struct Rect r;

    if (idx < 0 || idx > 4)
        return;
    r = ui->set_card[idx];
    if (r.w <= 0) {
        ui_mark_all(ui);
        return;
    }
    ui_mark_dirty(ui, r.x - 2 * ui->u, r.y - 2 * ui->u,
                  r.w + 4 * ui->u, r.h + 4 * ui->u);
}

/* The home icons draw a pressed border outside their rect; only repaint the
 * affected icon area when the selected icon changes. */
static void mark_home_icon(struct Ui *ui, int i)
{
    int m = 5 * ui->u;

    if (i < 0 || i > 2)
        return;
    ui_mark_dirty(ui, ui->icon_rect[i].x - m, ui->icon_rect[i].y - m,
                  ui->icon_rect[i].w + 2 * m, ui->icon_rect[i].h + 2 * m);
}

static int lock_clock_scale(const struct Ui *ui)
{
    int cs = min_int(ui->w, ui->h) / 110;

    if (cs < 5)
        cs = 5;
    if (cs > 16)
        cs = 16;
    while (cs > 5 && gfx_text_width(ui->clock, cs) > ui->w * 92 / 100)
        cs--;
    return cs;
}

static void mark_lock_clock(struct Ui *ui)
{
    int w = ui->w, h = ui->h;
    int cs = lock_clock_scale(ui);
    int time_h = 16 * cs;
    int time_y = ui->status_h + (h - ui->status_h - time_h) / 2;

    ui_mark_dirty(ui, 0, time_y - 2, w, time_h + 4);
}

static void update_clock(struct Ui *ui, time_t now)
{
    struct tm tm;
    char buf[12];
    char dbuf[32];

    localtime_r(&now, &tm);
    snprintf(buf, sizeof(buf), "%02d:%02d:%02d",
             tm.tm_hour, tm.tm_min, tm.tm_sec);
    strftime(dbuf, sizeof(dbuf), "%Y-%m-%d %a", &tm);
    if (strcmp(buf, ui->clock) != 0 || strcmp(dbuf, ui->date) != 0) {
        snprintf(ui->clock, sizeof(ui->clock), "%s", buf);
        snprintf(ui->date, sizeof(ui->date), "%s", dbuf);
    }
}

void ui_init(struct Ui *ui, int w, int h, const struct UiHwInfo *hw)
{
    memset(ui, 0, sizeof(*ui));
    ui->w = w;
    ui->h = h;
    /* Round to the nearest 360-wide step rather than truncating: a calibrated
     * area of e.g. 1063x1803 is only 1.6% narrower than 1080x1920 and must
     * keep the same UI/font size instead of dropping from 3x to 2x. */
    {
        int m = min_int(w, h);
        ui->u = (m + 180) / 360;
        if (ui->u < 1)
            ui->u = 1;
        /* Keep the three home icons (76u each + two 40u gaps) on screen. */
        while (ui->u > 1 && 308 * ui->u > m)
            ui->u--;
    }
    /* Status bar, application title bar and terminal tab bar share one
     * height, adjustable as a percentage of the UI height. */
    ui->bar_height = CONFIG_DEFAULT_BAR_HEIGHT;
    ui->status_h = ui->header_h = ui->tab_h =
        max_int(30, h * CONFIG_DEFAULT_BAR_HEIGHT / 100);
    ui->status_margin_left = CONFIG_DEFAULT_STATUS_MARGIN_LEFT;
    ui->status_margin_right = CONFIG_DEFAULT_STATUS_MARGIN_RIGHT;
    ui->key_h = min_int(46 * ui->u, max_int(20, h * 36 / 100 / KB_ROWS));
    ui->screen = SCR_LOCK;
    ui->active_key = -1;
    if (hw) {
        ui->hw = *hw;
        ui->hw.fb_path[sizeof(ui->hw.fb_path) - 1] = 0;
        ui->hw.fb_id[sizeof(ui->hw.fb_id) - 1] = 0;
        ui->hw.touch_path[sizeof(ui->hw.touch_path) - 1] = 0;
        ui->hw.touch_name[sizeof(ui->hw.touch_name) - 1] = 0;
        ui->hw.touch_summary[sizeof(ui->hw.touch_summary) - 1] = 0;
    }
    sysinfo_init(&ui->sys);
    update_clock(ui, time(NULL));
    ui->last_net_check = 0;
    ui->last_bat_check = 0;
    ui->last_activity_ms = ui_now_ms();
    ui->screen_off = 0;
    ui->off_timeout = CONFIG_DEFAULT_OFF_TIMEOUT;
    ui->lockscreen_enabled = CONFIG_DEFAULT_LOCK_SCREEN ? 1 : 0;
    ui->double_tap_wake = 1;
    ui->stop_android = 0;
    ui->wifi_backend = WIFI_BACKEND_NONE;
    ui->dimmed = 0;
    ui->saved_brightness = 0;
    ui->wake_brightness_pending = 0;
    ui->wake_tap_armed = 0;
    ui->wake_touch_active = 0;
    ui->wake_start_x = ui->wake_start_y = 0;
    ui->wake_tap_ms = 0;
    ui->wifi_net_press_ms = 0;
    theme_set_accent_index(CONFIG_DEFAULT_THEME_ACCENT);
    terminal_init(ui);
    home_layout(ui);
    ui_mark_all(ui);
}

void ui_free(struct Ui *ui)
{
    terminal_free(ui);
}

/* Rebuild the desktop layout for a new display/touch area while keeping
 * every terminal pty and its scrollback alive. */
void ui_reinit_preserving_term(struct Ui *ui, int w, int h,
                               const struct UiHwInfo *hw)
{
    struct TermTab saved[TERM_MAX_TABS];
    int count = ui->tab_count, active = ui->active_tab;
    int persist = ui->persist, lock = ui->lockscreen_enabled;
    int bar = ui->bar_height, timeout = ui->off_timeout;
    int margin_l = ui->status_margin_left;
    int margin_r = ui->status_margin_right;
    unsigned int accent = theme_accent_rgb();
    int wifi_backend = ui->wifi_backend;
    struct BrightnessInfo bright = ui->sys.bright;

    memcpy(saved, ui->tabs, sizeof(saved));
    ui_init(ui, w, h, hw);
    memcpy(ui->tabs, saved, sizeof(ui->tabs));
    ui->tab_count = count;
    ui->active_tab = active;
    ui->persist = persist;
    ui->lockscreen_enabled = lock;
    ui_set_bar_height(ui, bar);
    ui->status_margin_left = margin_l;
    ui->status_margin_right = margin_r;
    theme_set_accent_rgb(accent);
    ui->wifi_backend = wifi_backend;
    ui->off_timeout = timeout;
    if (bright.available)
        ui->sys.bright = bright;
    ui->screen = SCR_HOME;
    terminal_resize_all(ui);
    ui_mark_all(ui);
}

static void relock_now(struct Ui *ui)
{
    ui->screen = SCR_LOCK;
    ui->lock_drag = 0;
    ui->lock_progress = 0;
    ui->active_ctl = CTL_NONE;
    ui->active_key = -1;
    ui->slider_drag = 0;
    ui->timeout_drag = 0;
    ui->term_scroll_drag = 0;
    ACTIVE_TAB(ui)->hist_view = 0;
}

/* Lock and turn the backlight fully off right now (power-menu 熄屏 or the
 * idle timeout).  A later double-tap restores saved_brightness. */
static void enter_screen_off(struct Ui *ui)
{
    if (ui->lockscreen_enabled && ui->screen != SCR_LOCK)
        relock_now(ui);
    if (ui->sys.bright.available) {
        if (!ui->dimmed)
            ui->saved_brightness = ui->sys.bright.raw;
        sysinfo_set_brightness_raw(&ui->sys, 0);
    }
    ui->screen_off = 1;
    ui->dimmed = 0;
    ui->wake_brightness_pending = 0;
    ui->power_menu = 0;
    ui->wake_tap_armed = 0;
    ui->wake_touch_active = 0;
    ui_clear_dirty(ui);
}

static void wake_screen(struct Ui *ui)
{
    ui->wake_tap_armed = 0;
    ui->wake_touch_active = 0;
    ui->screen_off = 0;
    ui->wake_brightness_pending =
        (ui->sys.bright.available && ui->saved_brightness > 0) ? 1 : 0;
    ui->dimmed = 0;
    if (ui->lockscreen_enabled)
        relock_now(ui);
    terminal_cursor_reset(ui);
    ui->last_activity_ms = ui_now_ms();
    ui_mark_all(ui);
}

void ui_power_key(struct Ui *ui)
{
    if (ui->screen_off)
        wake_screen(ui);
    else
        enter_screen_off(ui);
}

void ui_power_menu_open(struct Ui *ui)
{
    if (ui->screen_off)
        wake_screen(ui);
    ui->power_menu = 1;
    ui->active_ctl = CTL_NONE;
    ui->active_key = -1;
    ui->last_activity_ms = ui_now_ms();
    ui_mark_all(ui);
}

int ui_tick(struct Ui *ui, time_t now)
{
    int changed = 0, status_changed = 0;
    char old_clock[12];
    char old_date[32];
    char old_ip[16];
    int old_has;
    int old_pct;
    char old_status[24];
    long long idle = ui_now_ms() - ui->last_activity_ms;

    if (idle < 0)
        idle = 0;

    if (!ui->screen_off && !ui->power_menu && !ui->tab_close_confirm &&
        ui->off_timeout > 0) {
        long long off_ms = (long long)ui->off_timeout * 1000;
        long long pre_ms = off_ms - 10000;

        if (pre_ms < 0)
            pre_ms = 0;
        /* At the timeout: lock (if needed) and blank the backlight. */
        if (idle >= off_ms) {
            enter_screen_off(ui);
            update_clock(ui, now);
            return 0;
        }
        /* 10 seconds before the timeout: lock (if enabled) and dim. */
        if (pre_ms > 0 && idle >= pre_ms) {
            if (ui->lockscreen_enabled && ui->screen != SCR_LOCK) {
                relock_now(ui);
                ui_mark_all(ui);
                changed = 1;
            }
            if (ui->sys.bright.available && !ui->dimmed) {
                int dimraw = ui->sys.bright.max * 10 / 100;
                if (dimraw < 1)
                    dimraw = 1;
                ui->saved_brightness = ui->sys.bright.raw;
                sysinfo_set_brightness_raw(&ui->sys, dimraw);
                ui->dimmed = 1;
            }
        }
    }
    if (ui->screen_off) {
        update_clock(ui, now);
        return 0;
    }

    snprintf(old_clock, sizeof(old_clock), "%s", ui->clock);
    snprintf(old_date, sizeof(old_date), "%s", ui->date);
    update_clock(ui, now);
    if (strcmp(old_clock, ui->clock) != 0 || strcmp(old_date, ui->date) != 0) {
        changed = 1;
        if (ui->screen == SCR_LOCK)
            mark_lock_clock(ui);
        else
            status_changed = 1;
    }

    if (ui->last_net_check == 0 || now - ui->last_net_check >= 2) {
        snprintf(old_ip, sizeof(old_ip), "%s", ui->sys.ip);
        old_has = ui->sys.has_ip;
        sysinfo_refresh_net(&ui->sys);
        if (old_has != ui->sys.has_ip || strcmp(old_ip, ui->sys.ip) != 0) {
            changed = 1;
            if (ui->screen == SCR_SETTINGS)
                ui_mark_all(ui);
            if (ui->screen != SCR_LOCK)
                status_changed = 1;
        }
        ui->last_net_check = now;
    }
    if (ui->last_bat_check == 0 || now - ui->last_bat_check >= 2) {
        old_pct = ui->sys.bat.percent;
        snprintf(old_status, sizeof(old_status), "%s", ui->sys.bat.status);
        sysinfo_refresh_battery(&ui->sys);
        if (old_pct != ui->sys.bat.percent ||
            strcmp(old_status, ui->sys.bat.status) != 0) {
            changed = 1;
            status_changed = 1;
        }
        ui->last_bat_check = now;
    }
    if (status_changed)
        ui_mark_dirty(ui, 0, 0, ui->w, ui->status_h);
    terminal_cursor_blink_tick(ui);
    return changed;
}

/* ------------------------------------------------------------------ */
/* rendering                                                          */
/* ------------------------------------------------------------------ */

static void draw_battery_icon(struct Ui *ui, struct Gfx *g, int x, int y,
                              int level, int charging)
{
    int u = ui->u;
    int bw = 30 * u, bh = 15 * u, nub = 3 * u;
    int border = max_int(2, u);
    int inner_w, inner_h, fillw;
    uint32_t fg = theme_col(g, &fb_theme.fg);
    uint32_t bg = theme_col(g, &fb_theme.bar);
    uint32_t fill;

    gfx_fill(g, x, y, bw, bh, fg);
    gfx_fill(g, x + border, y + border, bw - 2 * border, bh - 2 * border, bg);
    gfx_fill(g, x + bw, y + bh / 4, nub, bh / 2, fg);
    if (level < 0)
        return;
    if (charging)
        fill = theme_col(g, &fb_theme.ok);
    else if (level <= 15)
        fill = theme_col(g, &fb_theme.danger);
    else if (level <= 35)
        fill = theme_col(g, &fb_theme.warn);
    else
        fill = theme_col(g, &fb_theme.ok);
    inner_w = bw - 4 * border;
    inner_h = bh - 4 * border;
    fillw = inner_w * level / 100;
    if (fillw < 0)
        fillw = 0;
    if (fillw > inner_w)
        fillw = inner_w;
    if (fillw > 0)
        gfx_fill(g, x + 2 * border, y + 2 * border, fillw, inner_h, fill);
}

static void draw_status(struct Ui *ui, struct Gfx *g)
{
    int u = ui->u;
    int ts = max_int(1, u);
    int th = 16 * ts, ty = (ui->status_h - th) / 2;
    uint32_t bg = theme_col(g, &fb_theme.bar);
    uint32_t fg = theme_col(g, &fb_theme.fg);
    int icon_x, icon_y, text_w, btxt_x;
    int time_x, time_w, ip_ts, ip_w, free_x0, free_x1;
    int margin_l = ui->w * ui->status_margin_left / 100;
    int margin_r = ui->w * ui->status_margin_right / 100;
    const char *ips;
    char btxt[32];
    int level = -1, charging = 0;

    gfx_fill(g, 0, 0, ui->w, ui->status_h, bg);
    gfx_fill(g, 0, ui->status_h - max_int(1, u / 2), ui->w,
             max_int(1, u / 2), theme_col(g, &fb_theme.line));

    if (ui->sys.bat.present && ui->sys.bat.percent >= 0) {
        level = ui->sys.bat.percent;
        charging = strncasecmp(ui->sys.bat.status, "charging", 8) == 0;
        if (charging)
            snprintf(btxt, sizeof(btxt), "%d%%+", level);
        else
            snprintf(btxt, sizeof(btxt), "%d%%", level);
    } else if (ui->sys.bat.present) {
        snprintf(btxt, sizeof(btxt), "??%%");
    } else {
        snprintf(btxt, sizeof(btxt), "%s", T("AC"));
    }
    icon_x = ui->w - 16 * u - 33 * u - margin_r;
    icon_y = (ui->status_h - 15 * u) / 2;
    text_w = gfx_text_width(btxt, ts);
    btxt_x = icon_x - 8 * u - text_w;
    gfx_text(g, btxt_x, ty, btxt, ts, fg);
    draw_battery_icon(ui, g, icon_x, icon_y, level, charging);
    ui->batt_rect.x = btxt_x - 6 * u;
    ui->batt_rect.y = 0;
    ui->batt_rect.w = (icon_x + 33 * u + 6 * u) - ui->batt_rect.x;
    ui->batt_rect.h = ui->status_h;

    /* Time and IP are shown on desktop/app screens, hidden on the lock
     * screen. */
    if (ui->screen == SCR_LOCK)
        return;
    time_x = 16 * u + margin_l;
    time_w = gfx_text_width(ui->clock, ts);
    gfx_text(g, time_x, ty, ui->clock, ts, fg);

    ips = ui->sys.has_ip ? ui->sys.ip : T("no ip");
    ip_ts = ts;
    free_x0 = time_x + time_w + 4 * u;
    free_x1 = btxt_x - 4 * u;
    if (free_x1 <= free_x0) {
        free_x0 = time_x + time_w;
        free_x1 = btxt_x;
    }
    ip_w = gfx_text_width(ips, ip_ts);
    while (ip_ts > 1 && ip_w + 8 * u > free_x1 - free_x0) {
        ip_ts--;
        ip_w = gfx_text_width(ips, ip_ts);
    }
    if (free_x1 > free_x0 && ip_w + 8 * u <= free_x1 - free_x0) {
        gfx_text(g, free_x0 + (free_x1 - free_x0 - ip_w) / 2,
                 (ui->status_h - 16 * ip_ts) / 2, ips, ip_ts,
                 ui->sys.has_ip ? theme_col(g, &fb_theme.ok) :
                                  col(g, 150, 128, 128));
    }
}

static void render_lock(struct Ui *ui, struct Gfx *g)
{
    int u = ui->u, w = ui->w, h = ui->h;
    int cs = lock_clock_scale(ui);
    int time_h, time_w, time_y;
    int track_x, track_w, track_h, track_y, travel, knob_x, fillw, hint_y;
    int i, y0, y1;
    uint32_t dim = theme_col(g, &fb_theme.dim);

    /* dark vertical gradient, a bit deeper than the home screen; only the
     * rows inside the dirty clip need to be repainted */
    y0 = max_int(ui->status_h, g->clip_y);
    y1 = min_int(h, g->clip_y + g->clip_h);
    for (i = y0; i < y1; i++) {
        int t = (i - ui->status_h) * 256 / max_int(1, h - ui->status_h);
        int r = 15 - 7 * t / 256;
        int gg = 25 - 17 * t / 256;
        int b = 39 - 29 * t / 256;
        gfx_fill(g, 0, i, w, 1, col(g, r, gg, b));
    }

    time_h = 16 * cs;
    time_w = gfx_text_width(ui->clock, cs);
    /* Only the big clock in the middle; date and "Locked" are gone. */
    time_y = ui->status_h + (h - ui->status_h - time_h) / 2;
    gfx_text(g, (w - time_w) / 2, time_y, ui->clock, cs,
             theme_col(g, &fb_theme.bright));

    track_x = w * 8 / 100;
    track_w = w - 2 * track_x;
    track_h = SLIDER_TH_U * u;
    track_y = h - h * 10 / 100 - track_h;
    travel = track_w - track_h;
    knob_x = track_x + travel * ui->lock_progress / 100;
    ui->lock_track_x = track_x;
    ui->lock_track_y = track_y;
    ui->lock_track_w = track_w;
    ui->lock_track_h = track_h;
    hint_y = track_y - 16 * u - 20 * u;
    text_center(g, w / 2, hint_y, T("Slide right to unlock"), u, dim);

    fillw = knob_x + track_h - track_x;
    ui_kit_slider(g, track_x, track_y, track_w, track_h, fillw, knob_x,
                     u, theme_col(g, &fb_theme.bright));
}

static void render_home(struct Ui *ui, struct Gfx *g)
{
    const struct HomeApp *apps;
    int count, i, gy0, gy1;
    int u = ui->u;
    int rad = ui_radius(ui);
    uint32_t label = theme_col(g, &fb_theme.fg);
    uint32_t border = theme_col(g, &fb_theme.bright);

    apps = home_apps(&count);
    home_layout(ui);

    gy0 = max_int(ui->status_h, g->clip_y);
    gy1 = min_int(ui->h, g->clip_y + g->clip_h);
    for (i = gy0; i < gy1; i++) {
        int t = (i - ui->status_h) * 256 / max_int(1, ui->h - ui->status_h);
        int r = 23 - 12 * t / 256;
        int gg = 34 - 20 * t / 256;
        int b = 50 - 30 * t / 256;
        gfx_fill(g, 0, i, ui->w, 1, col(g, r, gg, b));
    }

    for (i = 0; i < count; i++) {
        const struct HomeApp *app = &apps[i];
        const struct Rect *r = &ui->icon_rect[app->id];
        int active = ui->active_ctl == CTL_ICON &&
                     ui->active_key == app->id;
        if (active) {
            int b = 3 * u;
            gfx_round_rect(g, r->x - b, r->y - b, r->w + 2 * b,
                           r->w + 2 * b, rad + b, border);
        }
        gfx_round_rect(g, r->x, r->y, r->w, r->w, rad,
                       col(g, app->r, app->g, app->b));
        text_center(g, r->x + r->w / 2, r->y + r->w + 12 * u, T(app->label),
                    u, active ? border : label);
    }
}

static void draw_settings_row_value(struct Ui *ui, struct Gfx *g,
                                   const struct Rect *card, int fs,
                                   const char *text, int chevron)
{
    int u = ui->u;
    int right = card->x + card->w - 10 * u;
    int w = gfx_text_width(text, fs);
    int ty = card->y + (card->h - 16 * fs) / 2;
    uint32_t dim = theme_col(g, &fb_theme.dim);

    if (chevron) {
        int cw = gfx_text_width(">", u);
        int cx = right - cw;
        gfx_text(g, cx, card->y + (card->h - 16 * u) / 2, ">", u,
                 theme_col(g, &fb_theme.accent_hi));
        right = cx - 8 * u;
    }
    if (w + 8 * u < right - (card->x + 10 * u))
        gfx_text(g, right - w, ty, text, fs, dim);
}

static void wifi_refresh(struct Ui *ui, int scan)
{
    struct WifiStatus st;
    int n, st_rc;

    if (ui->wifi_backend == WIFI_BACKEND_NONE)
        ui->wifi_backend = wifi_default_backend();
    ui->wifi_enabled = 0;
    ui->wifi_connected = 0;
    ui->wifi_ssid[0] = 0;
    ui->wifi_scan_error = 0;
    if (scan)
        ui->wifi_scroll = 0;
    if (ui->wifi_backend < 0 ||
        !wifi_backend_available(ui->wifi_backend)) {
        ui->wifi_count = 0;
        return;
    }
    st_rc = wifi_status(ui->wifi_backend, &st);
    if (st_rc == 0) {
        ui->wifi_enabled = st.enabled;
        ui->wifi_connected = st.connected;
        snprintf(ui->wifi_ssid, sizeof(ui->wifi_ssid), "%s", st.ssid);
    } else if (st_rc == WIFI_BACKEND_UNAVAILABLE) {
        /* Android's vendor wpa_cli can connect to no usable supplicant and
         * block for ~10s.  Do not probe it again this run. */
        ui->wifi_backend = WIFI_BACKEND_UNAVAILABLE;
        return;
    }
    if (!scan)
        return;
    if (!ui->wifi_enabled) {
        ui->wifi_count = 0;
        return;
    }
    n = wifi_scan(ui->wifi_backend, ui->wifi_networks, WIFI_MAX_NETWORKS);
    if (n < 0) {
        ui->wifi_count = 0;
        ui->wifi_scan_error = 1;
    } else {
        ui->wifi_count = n;
    }
}

static void wifi_pass_sink(void *ctx, const char *bytes, size_t len)
{
    struct Ui *ui = ctx;
    unsigned char c;

    if (len != 1)
        return;
    c = (unsigned char)bytes[0];
    if (c == 0x7f || c == 8) {
        if (ui->wifi_password_len > 0)
            ui->wifi_password[--ui->wifi_password_len] = 0;
        return;
    }
    if (c >= 32 && c < 127 &&
        ui->wifi_password_len < (int)sizeof(ui->wifi_password) - 1) {
        ui->wifi_password[ui->wifi_password_len++] = (char)c;
        ui->wifi_password[ui->wifi_password_len] = 0;
    }
}

static void wifi_connect_selected(struct Ui *ui)
{
    if (ui->wifi_backend < 0 ||
        !wifi_backend_available(ui->wifi_backend) ||
        ui->wifi_selected_net < 0 ||
        ui->wifi_selected_net >= ui->wifi_count)
        return;
    wifi_connect(ui->wifi_backend,
                 ui->wifi_networks[ui->wifi_selected_net].ssid,
                 ui->wifi_password_len ? ui->wifi_password : NULL);
    ui->wifi_pass_mode = 0;
    ui->kb_visible = 0;
    ui->wifi_password_len = 0;
    ui->wifi_password[0] = 0;
    ui->active_ctl = CTL_NONE;
    ui->active_key = -1;
    wifi_refresh(ui, 1);
    ui_mark_all(ui);
}

static void wifi_key_pressed(struct Ui *ui, int key)
{
    int result;

    if (!ui->wifi_pass_mode || key < 0)
        return;
    result = keyboard_press(ui, key, wifi_pass_sink, ui);
    if (result == KB_RESULT_ENTER)
        wifi_connect_selected(ui);
    ui_mark_all(ui);
}

static void wifi_hidden_clear(struct Ui *ui)
{
    ui->wifi_hidden_mode = 0;
    ui->kb_visible = 0;
    ui->active_ctl = CTL_NONE;
    ui->active_key = -1;
    ui_mark_all(ui);
}

static void wifi_hidden_sink(void *ctx, const char *bytes, size_t len)
{
    struct Ui *ui = ctx;
    unsigned char c;

    if (len != 1)
        return;
    c = (unsigned char)bytes[0];
    if (c == 0x7f || c == 8) {
        if (ui->wifi_hidden_focus == 0) {
            if (ui->wifi_hidden_ssid_len > 0)
                ui->wifi_hidden_ssid[--ui->wifi_hidden_ssid_len] = 0;
        } else if (ui->wifi_hidden_password_len > 0) {
            ui->wifi_hidden_password[--ui->wifi_hidden_password_len] = 0;
        }
        return;
    }
    if (c < 32 || c >= 127)
        return;
    if (ui->wifi_hidden_focus == 0 &&
        ui->wifi_hidden_ssid_len < (int)sizeof(ui->wifi_hidden_ssid) - 1) {
        ui->wifi_hidden_ssid[ui->wifi_hidden_ssid_len++] = (char)c;
        ui->wifi_hidden_ssid[ui->wifi_hidden_ssid_len] = 0;
    } else if (ui->wifi_hidden_focus == 1 &&
               ui->wifi_hidden_password_len <
                   (int)sizeof(ui->wifi_hidden_password) - 1) {
        ui->wifi_hidden_password[ui->wifi_hidden_password_len++] = (char)c;
        ui->wifi_hidden_password[ui->wifi_hidden_password_len] = 0;
    }
}

static void wifi_hidden_connect(struct Ui *ui)
{
    const char *password;

    if (!ui->wifi_hidden_mode)
        return;
    if (!ui->wifi_hidden_ssid_len) {
        ui->wifi_hidden_focus = 0;
        ui_mark_all(ui);
        return;
    }
    if (ui->wifi_hidden_secure && !ui->wifi_hidden_password_len) {
        ui->wifi_hidden_focus = 1;
        ui_mark_all(ui);
        return;
    }
    password = ui->wifi_hidden_secure ? ui->wifi_hidden_password : NULL;
    wifi_connect_hidden(ui->wifi_backend, ui->wifi_hidden_ssid, password);
    wifi_hidden_clear(ui);
    wifi_refresh(ui, 1);
    ui_mark_all(ui);
}

static void wifi_hidden_key_pressed(struct Ui *ui, int key)
{
    int result;

    if (!ui->wifi_hidden_mode || key < 0)
        return;
    result = keyboard_press(ui, key, wifi_hidden_sink, ui);
    if (result == KB_RESULT_ENTER) {
        if (ui->wifi_hidden_secure && ui->wifi_hidden_focus == 0)
            ui->wifi_hidden_focus = 1;
        else
            wifi_hidden_connect(ui);
    }
    ui_mark_all(ui);
}

static void wifi_begin_hidden(struct Ui *ui)
{
    ui->wifi_pass_mode = 0;
    ui->wifi_hidden_mode = 1;
    ui->wifi_hidden_secure = 1;
    ui->wifi_hidden_focus = 0;
    ui->wifi_hidden_ssid_len = 0;
    ui->wifi_hidden_ssid[0] = 0;
    ui->wifi_hidden_password_len = 0;
    ui->wifi_hidden_password[0] = 0;
    ui->kb_visible = 1;
    ui->kb_page = 0;
    ui->shift = ui->ctrl = ui->alt = 0;
    ui->active_ctl = CTL_NONE;
    ui->active_key = -1;
    ui_mark_all(ui);
}

static void wifi_scroll_to(struct Ui *ui, int y)
{
    int usable = ui->wifi_scrollbar_rect.h - ui->wifi_scroll_thumb_rect.h;
    int rel = y - ui->wifi_scrollbar_rect.y;

    if (usable <= 0 || ui->wifi_scroll_max <= 0)
        return;
    if (rel < 0)
        rel = 0;
    if (rel > usable)
        rel = usable;
    ui->wifi_scroll = rel * ui->wifi_scroll_max / usable;
    ui_mark_all(ui);
}

static void wifi_begin_password(struct Ui *ui, int idx)
{
    if (idx < 0 || idx >= ui->wifi_count)
        return;
    ui->wifi_selected_net = idx;
    ui->wifi_hidden_mode = 0;
    ui->wifi_pass_mode = 1;
    ui->wifi_password_len = 0;
    ui->wifi_password[0] = 0;
    ui->kb_visible = 1;
    ui->kb_page = 0;
    ui->shift = ui->ctrl = ui->alt = 0;
    ui->active_ctl = CTL_NONE;
    ui->active_key = -1;
    ui_mark_all(ui);
}


void ui_long_press_tick(struct Ui *ui)
{
    if (ui->screen != SCR_SETTINGS || ui->settings_page != 3 ||
        ui->screen_off || ui->active_ctl != CTL_WIFI_NET ||
        ui->active_key < 0 || ui->active_key >= ui->wifi_count)
        return;
    if (ui_now_ms() - ui->wifi_net_press_ms < 600)
        return;
    wifi_begin_password(ui, ui->active_key);
    ui_mark_all(ui);
}

static void wifi_ssid_copy(char *dst, size_t n, const char *src,
                           int scale, int maxw);

static const char *wifi_root_text(const struct Ui *ui, char *buf, size_t n,
                                  int scale, int maxw)
{

    if (ui->wifi_backend < 0 ||
        !wifi_backend_available(ui->wifi_backend))
        return T("no backend");
    if (!ui->wifi_enabled)
        return T("off");
    if (!ui->wifi_connected || !ui->wifi_ssid[0])
        return T("not connected");
    wifi_ssid_copy(buf, n, ui->wifi_ssid, scale, maxw);
    return buf;
}

/* UTF-8-aware display copy: truncate at a glyph boundary with ".." and
 * bound the pixel width, so mixed ASCII/Chinese SSIDs never collide with
 * the controls on the right. */
static void wifi_ssid_copy(char *dst, size_t n, const char *src,
                           int scale, int maxw)
{
    size_t i = 0, j = 0, len;
    int ellipsis_w;

    if (n == 0)
        return;
    dst[0] = 0;
    if (maxw < 0)
        maxw = 0;
    len = strlen(src);
    ellipsis_w = gfx_text_width("..", scale);
    while (i < len) {
        size_t next = utf8_index_next(src, i, len);
        size_t clen = next - i;
        unsigned char c = (unsigned char)src[i];

        if (c < 32) {
            i = next;
            continue;
        }
        if (j + clen + 1 >= n)
            break;
        memcpy(dst + j, src + i, clen);
        dst[j + clen] = 0;
        if (gfx_text_width(dst, scale) + (next < len ? ellipsis_w : 0) > maxw) {
            dst[j] = 0;
            break;
        }
        j += clen;
        i = next;
    }
    if (i < len && j + 3 < n) {
        dst[j++] = '.';
        dst[j++] = '.';
        dst[j] = 0;
    }
}

static void render_settings_wifi(struct Ui *ui, struct Gfx *g)
{
    int u = ui->u, x0 = 16 * u, gap = 8 * u, th = 24 * u;
    int y = ui->status_h + ui->header_h + 24 * u;
    int w = ui->w - 2 * x0;
    int fs = max_int(1, u - 1);
    int scan_w = 36 * u, scan_h = 22 * u;
    int list_y, row_h, row_gap = 4 * u, max_rows, i;
    int ssid_fs = max_int(2, u + 1), meta_fs = max_int(2, u);
    int sb_w = ui_radius(ui), sb_gap = max_int(2, u);
    int backend = ui->wifi_backend;
    int available = backend >= 0 && wifi_backend_available(backend);
    char status[64];
    uint32_t fg = theme_col(g, &fb_theme.fg);
    uint32_t dim = theme_col(g, &fb_theme.dim);
    struct Rect r;

    if (ui->wifi_hidden_mode) {
        char shown[80], src[80], stars[40];
        int i, shown_n, label_w;
        int sec_w = 34 * u, sec_gap = 4 * u, sec_h = 22 * u;
        int sec_x, sec_y;
        int focus = ui->wifi_hidden_focus;

        r.x = x0;
        r.y = y;
        r.w = w;
        r.h = 40 * u;
        ui_kit_card(ui, g, &r, focus == 0);
        ui->wifi_hidden_ssid_rect = r;
        gfx_text(g, r.x + 10 * u, r.y + (r.h - 16 * fs) / 2,
                 T("SSID"), fs, dim);
        label_w = gfx_text_width(T("SSID"), fs);
        snprintf(src, sizeof(src), "%s%s", ui->wifi_hidden_ssid,
                 focus == 0 ? "_" : "");
        wifi_ssid_copy(shown, sizeof(shown), src, u,
                       r.w - 20 * u - label_w - 8 * u);
        gfx_text(g, r.x + r.w - 10 * u - gfx_text_width(shown, u),
                 r.y + (r.h - 16 * u) / 2, shown, u, fg);
        y += r.h + gap;

        r.x = x0;
        r.y = y;
        r.w = w;
        r.h = 40 * u;
        ui_kit_card(ui, g, &r, ui->active_ctl == CTL_WIFI_HIDDEN_SEC);
        gfx_text(g, r.x + 10 * u, r.y + (r.h - 16 * fs) / 2,
                 T("security"), fs, dim);
        sec_x = x0 + w - 10 * u - (2 * sec_w + sec_gap);
        sec_y = y + (40 * u - sec_h) / 2;
        for (i = 0; i < 2; i++) {
            int lit = ui->wifi_hidden_secure == i ||
                      (ui->active_ctl == CTL_WIFI_HIDDEN_SEC &&
                       ui->active_key == i);
            ui->wifi_hidden_sec_rect[i].x = sec_x + i * (sec_w + sec_gap);
            ui->wifi_hidden_sec_rect[i].y = sec_y;
            ui->wifi_hidden_sec_rect[i].w = sec_w;
            ui->wifi_hidden_sec_rect[i].h = sec_h;
            ui_kit_button(ui, g, &ui->wifi_hidden_sec_rect[i],
                          T(i ? "wpa" : "open"), lit);
        }
        y += r.h + gap;

        if (ui->wifi_hidden_secure) {
            r.x = x0;
            r.y = y;
            r.w = w;
            r.h = 40 * u;
            ui_kit_card(ui, g, &r, focus == 1);
            ui->wifi_hidden_pass_rect = r;
            gfx_text(g, r.x + 10 * u, r.y + (r.h - 16 * fs) / 2,
                     T("password"), fs, dim);
            shown_n = ui->wifi_hidden_password_len;
            if (shown_n > 24)
                shown_n = 24;
            for (i = 0; i < shown_n; i++)
                stars[i] = '*';
            if (focus == 1)
                stars[shown_n++] = '_';
            stars[shown_n] = 0;
            label_w = gfx_text_width(T("password"), fs);
            wifi_ssid_copy(shown, sizeof(shown), stars, u,
                           r.w - 20 * u - label_w - 8 * u);
            gfx_text(g, r.x + r.w - 10 * u - gfx_text_width(shown, u),
                     r.y + (r.h - 16 * u) / 2, shown, u, fg);
            y += r.h + gap;
        } else {
            memset(&ui->wifi_hidden_pass_rect, 0,
                   sizeof(ui->wifi_hidden_pass_rect));
        }

        {
            int cw = gfx_text_width(T("connect"), u) + 20 * u;
            ui->wifi_hidden_connect_rect.x = x0 + w - cw;
            ui->wifi_hidden_connect_rect.y = y;
            ui->wifi_hidden_connect_rect.w = cw;
            ui->wifi_hidden_connect_rect.h = 24 * u;
            ui_kit_button(ui, g, &ui->wifi_hidden_connect_rect, T("connect"),
                          ui->active_ctl == CTL_WIFI_HIDDEN_CONNECT);
            gfx_text(g, x0, y + (24 * u - 16 * fs) / 2,
                     T("Enter = connect    back = cancel"), fs, dim);
            y += 24 * u + gap;
        }
        keyboard_render(ui, g);
        return;
    }

    if (ui->wifi_pass_mode) {
        char ssid[64], masked[40];
        int shown, i;
        uint32_t fg = theme_col(g, &fb_theme.fg);

        if (ui->wifi_selected_net < 0 ||
            ui->wifi_selected_net >= ui->wifi_count) {
            ui->wifi_pass_mode = 0;
            ui->kb_visible = 0;
            ui_mark_all(ui);
            return;
        }
        r.x = x0;
        r.y = y;
        r.w = w;
        r.h = 40 * u;
        ui_kit_card(ui, g, &r, 0);
        gfx_text(g, r.x + 10 * u,
                 r.y + (r.h - 16 * fs) / 2, T("connect to"), fs,
                 theme_col(g, &fb_theme.dim));
        wifi_ssid_copy(ssid, sizeof(ssid),
                       ui->wifi_networks[ui->wifi_selected_net].ssid,
                       u, r.w - 20 * u - gfx_text_width(T("connect to"), fs) - 8 * u);
        gfx_text(g, r.x + r.w - 10 * u - gfx_text_width(ssid, u),
                 r.y + (r.h - 16 * u) / 2, ssid, u, fg);
        y += r.h + gap;

        shown = ui->wifi_password_len;
        if (shown > 24)
            shown = 24;
        for (i = 0; i < shown; i++)
            masked[i] = '*';
        masked[shown] = '_';
        masked[shown + 1] = 0;
        r.x = x0;
        r.y = y;
        r.w = w;
        r.h = 44 * u;
        ui_kit_card(ui, g, &r, 1);
        gfx_text(g, r.x + 10 * u, r.y + 10 * u, T("password"), fs,
                 theme_col(g, &fb_theme.dim));
        gfx_text(g, r.x + 10 * u, r.y + 28 * u, masked, u, fg);
        y += r.h + gap;
        gfx_text(g, x0, y, T("Enter = connect    back = cancel"), fs,
                 theme_col(g, &fb_theme.dim));
        keyboard_render(ui, g);
        return;
    }

    {
        int sw = 42 * u, sh = 20 * u, sw_gap = 8 * u;
        int sw_x = x0 + w - sw;
        int label_w = gfx_text_width("WiFi", u);
        int label_x = sw_x - sw_gap - label_w;
        int backend_end = label_x - gap;
        int bw = (backend_end - x0 - gap) / 2;

        if (bw < 1)
            bw = 1;
        for (i = 0; i < WIFI_BACKEND_COUNT; i++) {
            int lit = backend == i ||
                      (ui->active_ctl == CTL_WIFI_BACKEND &&
                       ui->active_key == i);
            ui->wifi_backend_rect[i].x = x0 + i * (bw + gap);
            ui->wifi_backend_rect[i].y = y;
            ui->wifi_backend_rect[i].w = bw;
            ui->wifi_backend_rect[i].h = th;
            ui_kit_button(ui, g, &ui->wifi_backend_rect[i],
                          wifi_backend_name(i), lit);
        }
        gfx_text(g, label_x, y + (th - 16 * u) / 2, "WiFi", u, fg);
        ui->wifi_page_switch_rect.x = sw_x;
        ui->wifi_page_switch_rect.y = y + (th - sh) / 2;
        ui->wifi_page_switch_rect.w = sw;
        ui->wifi_page_switch_rect.h = sh;
        ui_kit_switch(ui, g, sw_x, ui->wifi_page_switch_rect.y,
                      sw, sh, ui->wifi_enabled);
    }
    y += th + gap;

    if (backend < 0)
        snprintf(status, sizeof(status), "%s", T("no wifi backend"));
    else if (!available)
        snprintf(status, sizeof(status), "%s", T("backend unavailable"));
    else if (!ui->wifi_enabled)
        snprintf(status, sizeof(status), "%s", T("wifi is off"));
    else if (ui->wifi_scan_error)
        snprintf(status, sizeof(status), "%s", T("scan failed"));
    else if (ui->wifi_count == 0)
        snprintf(status, sizeof(status), "%s", T("no networks found"));
    else
        snprintf(status, sizeof(status), T("%d networks"), ui->wifi_count);
    gfx_text(g, x0, y + (scan_h - 16 * fs) / 2, status, fs, dim);
    ui->wifi_scan_rect.x = x0 + w - scan_w;
    ui->wifi_scan_rect.y = y;
    ui->wifi_scan_rect.w = scan_w;
    ui->wifi_scan_rect.h = scan_h;
    ui_kit_button(ui, g, &ui->wifi_scan_rect, T("scan"),
                  ui->active_ctl == CTL_WIFI_SCAN);
    {
        int hidden_w = 50 * u, hidden_gap = 4 * u;
        ui->wifi_hidden_rect.x = ui->wifi_scan_rect.x - hidden_gap - hidden_w;
        ui->wifi_hidden_rect.y = y;
        ui->wifi_hidden_rect.w = hidden_w;
        ui->wifi_hidden_rect.h = scan_h;
        ui_kit_button(ui, g, &ui->wifi_hidden_rect, T("hidden"),
                      ui->active_ctl == CTL_WIFI_HIDDEN);
    }
    y += scan_h + 10 * u;

    list_y = y;
    row_h = max_int(30 * u, 20 * ssid_fs);
    max_rows = (ui->h - 16 * u - list_y) / (row_h + row_gap);
    if (max_rows < 0)
        max_rows = 0;
    if (max_rows > WIFI_MAX_NETWORKS)
        max_rows = WIFI_MAX_NETWORKS;
    ui->wifi_visible_rows = max_rows;
    ui->wifi_scroll_max = ui->wifi_count > max_rows ?
                          ui->wifi_count - max_rows : 0;
    if (ui->wifi_scroll < 0)
        ui->wifi_scroll = 0;
    if (ui->wifi_scroll > ui->wifi_scroll_max)
        ui->wifi_scroll = ui->wifi_scroll_max;
    memset(ui->wifi_net_rect, 0, sizeof(ui->wifi_net_rect));
    memset(&ui->wifi_scrollbar_rect, 0, sizeof(ui->wifi_scrollbar_rect));
    memset(&ui->wifi_scroll_thumb_rect, 0, sizeof(ui->wifi_scroll_thumb_rect));
    {
        int row_w = w - (ui->wifi_scroll_max > 0 ? sb_w + sb_gap : 0);
        int start = ui->wifi_scroll;
        int shown = ui->wifi_count - start;
        if (shown > max_rows)
            shown = max_rows;
        for (i = 0; i < shown; i++) {
            int idx = start + i;
            const struct WifiNetwork *net = &ui->wifi_networks[idx];
            char ssid[64], meta[24];

            snprintf(meta, sizeof(meta), "%d%% %s", net->signal,
                     T(net->secured ? "wpa" : "open"));
            r.x = x0;
            r.y = list_y + i * (row_h + row_gap);
            r.w = row_w;
            r.h = row_h;
            ui->wifi_net_rect[idx] = r;
            ui_kit_card(ui, g, &r, net->connected ||
                        (ui->active_ctl == CTL_WIFI_NET &&
                         ui->active_key == idx));
            wifi_ssid_copy(ssid, sizeof(ssid), net->ssid, ssid_fs,
                           row_w - 20 * u - gfx_text_width(meta, meta_fs) - 8 * u);
            gfx_text(g, r.x + 10 * u,
                     r.y + (row_h - 16 * ssid_fs) / 2, ssid, ssid_fs,
                     net->connected ? theme_col(g, &fb_theme.accent_hi) : fg);
            gfx_text(g, r.x + r.w - 10 * u - gfx_text_width(meta, meta_fs),
                     r.y + (row_h - 16 * meta_fs) / 2, meta, meta_fs, dim);
        }
        if (ui->wifi_scroll_max > 0 && max_rows > 0) {
            int track_h = max_rows * row_h + (max_rows - 1) * row_gap;
            int thumb_h = track_h * max_rows / ui->wifi_count;
            int thumb_y;
            if (thumb_h < 8 * u)
                thumb_h = 8 * u;
            if (thumb_h > track_h)
                thumb_h = track_h;
            thumb_y = list_y +
                      (track_h - thumb_h) * ui->wifi_scroll /
                      ui->wifi_scroll_max;
            ui->wifi_scrollbar_rect.x = x0 + w - sb_w;
            ui->wifi_scrollbar_rect.y = list_y;
            ui->wifi_scrollbar_rect.w = sb_w;
            ui->wifi_scrollbar_rect.h = track_h;
            ui->wifi_scroll_thumb_rect.x = x0 + w - sb_w;
            ui->wifi_scroll_thumb_rect.y = thumb_y;
            ui->wifi_scroll_thumb_rect.w = sb_w;
            ui->wifi_scroll_thumb_rect.h = thumb_h;
            gfx_round_rect(g, x0 + w - sb_w, list_y, sb_w, track_h,
                           ui_radius(ui), theme_col(g, &fb_theme.track));
            gfx_round_rect(g, x0 + w - sb_w, thumb_y, sb_w, thumb_h,
                           ui_radius(ui), theme_col(g, &fb_theme.accent));
        }
    }
}

static void render_settings_root(struct Ui *ui, struct Gfx *g)
{
    int u = ui->u;
    int x0 = 16 * u;
    int y = ui->status_h + ui->header_h + 24 * u;
    int card_h = 56 * u, gap = 10 * u;
    int w = ui->w - 2 * x0;
    int fs = max_int(1, u - 1);
    char val[64];
    char btxt[16];
    uint32_t fg = theme_col(g, &fb_theme.fg);

    ui->set_root_wifi.x = x0;
    ui->set_root_wifi.y = y;
    ui->set_root_wifi.w = w;
    ui->set_root_wifi.h = card_h;
    y += card_h + gap;
    ui->set_root_display.x = x0;
    ui->set_root_display.y = y;
    ui->set_root_display.w = w;
    ui->set_root_display.h = card_h;
    y += card_h + gap;
#if CONFIG_LANG_ZH_CN
    ui->set_root_language.x = x0;
    ui->set_root_language.y = y;
    ui->set_root_language.w = w;
    ui->set_root_language.h = card_h;
    y += card_h + gap;
#endif
    ui->set_root_lock.x = x0;
    ui->set_root_lock.y = y;
    ui->set_root_lock.w = w;
    ui->set_root_lock.h = card_h;
    y += card_h + gap;
    ui->set_root_dt2w.x = x0;
    ui->set_root_dt2w.y = y;
    ui->set_root_dt2w.w = w;
    ui->set_root_dt2w.h = card_h;
    y += card_h + gap;
    ui->set_root_system.x = x0;
    ui->set_root_system.y = y;
    ui->set_root_system.w = w;
    ui->set_root_system.h = card_h;

    ui_kit_card(ui, g, &ui->set_root_wifi,
                       ui->active_ctl == CTL_SET_WIFI ||
                       ui->active_ctl == CTL_WIFI_SWITCH);
    gfx_text(g, ui->set_root_wifi.x + 10 * u,
             ui->set_root_wifi.y + (card_h - 16 * u) / 2,
             T("wifi"), u, fg);
    {
        int sw = 42 * u, sh = 20 * u;
        int sx = ui->set_root_wifi.x + ui->set_root_wifi.w - 10 * u - sw;
        int sy = ui->set_root_wifi.y + (card_h - sh) / 2;
        char wtext[64];
        const char *s;
        int tw, tx;
        int label_end = ui->set_root_wifi.x + 10 * u +
                        gfx_text_width(T("wifi"), u) + 8 * u;
        int maxw = sx - 8 * u - label_end;

        s = wifi_root_text(ui, wtext, sizeof(wtext), fs, maxw);
        tw = gfx_text_width(s, fs);
        tx = sx - 8 * u - tw;
        if (tx >= label_end)
            gfx_text(g, tx,
                     ui->set_root_wifi.y + (card_h - 16 * fs) / 2,
                     s, fs, theme_col(g, &fb_theme.dim));
        ui->wifi_switch_rect.x = sx;
        ui->wifi_switch_rect.y = sy;
        ui->wifi_switch_rect.w = sw;
        ui->wifi_switch_rect.h = sh;
        ui_kit_switch(ui, g, sx, sy, sw, sh, ui->wifi_enabled);
    }

    ui_kit_card(ui, g, &ui->set_root_display,
                       ui->active_ctl == CTL_SET_DISPLAY);
    gfx_text(g, ui->set_root_display.x + 10 * u,
             ui->set_root_display.y + (card_h - 16 * u) / 2,
             T("display"), u, fg);
    if (ui->sys.bright.available)
        snprintf(btxt, sizeof(btxt), "%d/%d",
                 ui->sys.bright.raw, ui->sys.bright.max);
    else
        snprintf(btxt, sizeof(btxt), "%s", T("n/a"));
    snprintf(val, sizeof(val), "%s  %s", btxt,
             T(timeout_labels[timeout_index(ui->off_timeout)]));
    draw_settings_row_value(ui, g, &ui->set_root_display, fs, val, 1);

#if CONFIG_LANG_ZH_CN
    ui_kit_card(ui, g, &ui->set_root_language,
                       ui->active_ctl == CTL_SET_LANGUAGE);
    gfx_text(g, ui->set_root_language.x + 10 * u,
             ui->set_root_language.y + (card_h - 16 * u) / 2,
             T("language"), u, fg);
    draw_settings_row_value(ui, g, &ui->set_root_language, fs,
                            lang_get() == LANG_ZH_CN ? "中文" : "English", 0);
#endif

    ui_kit_card(ui, g, &ui->set_root_lock,
                       ui->active_ctl == CTL_LOCKSWITCH);
    gfx_text(g, ui->set_root_lock.x + 10 * u,
             ui->set_root_lock.y + (card_h - 16 * u) / 2,
             T("lock screen"), u, fg);
    {
        int sw = 42 * u, sh = 20 * u;
        int sx = ui->set_root_lock.x + ui->set_root_lock.w - 10 * u - sw;
        int sy = ui->set_root_lock.y + (card_h - sh) / 2;
        ui->lock_switch_rect.x = sx;
        ui->lock_switch_rect.y = sy;
        ui->lock_switch_rect.w = sw;
        ui->lock_switch_rect.h = sh;
        ui_kit_switch(ui, g, sx, sy, sw, sh, ui->lockscreen_enabled);
    }

    ui_kit_card(ui, g, &ui->set_root_dt2w,
                       ui->active_ctl == CTL_DT2W_SWITCH);
    gfx_text(g, ui->set_root_dt2w.x + 10 * u,
             ui->set_root_dt2w.y + (card_h - 16 * u) / 2,
             T("double tap wake"), u, fg);
    {
        int sw = 42 * u, sh = 20 * u;
        int sx = ui->set_root_dt2w.x + ui->set_root_dt2w.w - 10 * u - sw;
        int sy = ui->set_root_dt2w.y + (card_h - sh) / 2;
        ui->dt2w_switch_rect.x = sx;
        ui->dt2w_switch_rect.y = sy;
        ui->dt2w_switch_rect.w = sw;
        ui->dt2w_switch_rect.h = sh;
        ui_kit_switch(ui, g, sx, sy, sw, sh, ui->double_tap_wake);
    }

    ui_kit_card(ui, g, &ui->set_root_system,
                       ui->active_ctl == CTL_SET_SYSTEM);
    gfx_text(g, ui->set_root_system.x + 10 * u,
             ui->set_root_system.y + (card_h - 16 * u) / 2,
             T("system"), u, fg);
    draw_settings_row_value(ui, g, &ui->set_root_system, fs,
                            T("diagnostics"), 1);
}

static void render_settings_display(struct Ui *ui, struct Gfx *g)
{
    int u = ui->u;
    int x0 = 16 * u, cp = 10 * u, th = SLIDER_TH_U * u, gap = 8 * u;
    int w = ui->w - 2 * x0;
    int y = ui->status_h + ui->header_h + 24 * u;
    int avail = ui->sys.bright.available;
    int raw = avail ? ui->sys.bright.raw : 0;
    int max = ui->sys.bright.max;
    int ls = max_int(1, u - 1);
    int inner_x, right, row_y, track_x0, track_x1, track_w, fillw, knob_x;
    int card_h, cur_idx, seg_gap, seg_w, span, i;
    struct Rect r;
    char val[32];
    uint32_t fg = theme_col(g, &fb_theme.fg);
    uint32_t dim = theme_col(g, &fb_theme.dim);
    uint32_t accent = theme_col(g, &fb_theme.accent_hi);
    int bright_active = ui->active_ctl == CTL_BR_MINUS ||
                        ui->active_ctl == CTL_BR_PLUS ||
                        ui->active_ctl == CTL_SLIDER;
    int bar_active = ui->active_ctl == CTL_BAR_MINUS ||
                     ui->active_ctl == CTL_BAR_PLUS ||
                     ui->active_ctl == CTL_BAR_SLIDER;
    int margin_active = ui->active_ctl == CTL_MARGIN_SLIDER ||
                        ui->active_ctl == CTL_MARGIN_L_MINUS ||
                        ui->active_ctl == CTL_MARGIN_L_PLUS ||
                        ui->active_ctl == CTL_MARGIN_R_MINUS ||
                        ui->active_ctl == CTL_MARGIN_R_PLUS;
    int theme_active = ui->active_ctl == CTL_THEME_MINUS ||
                       ui->active_ctl == CTL_THEME_PLUS;

    /* brightness card */
    inner_x = x0 + cp;
    right = x0 + w - cp;
    r.x = x0; r.y = y; r.w = w; r.h = 68 * u;
    ui->set_card[0] = r;
    ui_kit_card(ui, g, &r, bright_active);
    gfx_text(g, inner_x, y + cp, T("brightness"), u, fg);
    if (avail)
        snprintf(val, sizeof(val), "%d/%d", raw, max);
    else
        snprintf(val, sizeof(val), "%s", T("n/a"));
    gfx_text(g, right - gfx_text_width(val, u), y + cp, val, u,
             avail ? accent : dim);
    row_y = y + cp + 24 * u;
    ui->br_minus_rect.x = inner_x;
    ui->br_minus_rect.y = row_y;
    ui->br_minus_rect.w = th;
    ui->br_minus_rect.h = th;
    ui->br_plus_rect.x = right - th;
    ui->br_plus_rect.y = row_y;
    ui->br_plus_rect.w = th;
    ui->br_plus_rect.h = th;
    ui_kit_button(ui, g, &ui->br_minus_rect, "-",
                ui->active_ctl == CTL_BR_MINUS);
    ui_kit_button(ui, g, &ui->br_plus_rect, "+",
                ui->active_ctl == CTL_BR_PLUS);
    track_x0 = inner_x + th + 12 * u;
    track_x1 = right - th - 12 * u;
    ui->slider_x0 = track_x0;
    ui->slider_x1 = track_x1;
    ui->slider_rect.x = track_x0;
    ui->slider_rect.y = row_y;
    ui->slider_rect.w = track_x1 - track_x0;
    ui->slider_rect.h = th;
    track_w = track_x1 - track_x0;
    knob_x = track_x0;
    if (avail) {
        if (max > 1)
            knob_x = track_x0 + (track_w - th) * (raw - 1) / (max - 1);
        fillw = knob_x + th - track_x0;
        ui_kit_slider(g, track_x0, row_y, track_w, th, fillw, knob_x,
                         u, theme_col(g, &fb_theme.bright));
    } else {
        gfx_round_rect(g, track_x0, row_y, track_w, th, ui_radius(ui),
                       theme_col(g, &fb_theme.track));
    }
    y += 68 * u + gap;

    /* screen off card */
    card_h = 68 * u + 8 * u + 16 * ls;
    r.x = x0; r.y = y; r.w = w; r.h = card_h;
    ui->set_card[1] = r;
    ui_kit_card(ui, g, &r, ui->active_ctl == CTL_TIMEOUT);
    gfx_text(g, inner_x, y + cp, T("screen off"), u, fg);
    cur_idx = timeout_index(ui->off_timeout);
    gfx_text(g, right - gfx_text_width(T(timeout_labels[cur_idx]), u),
             y + cp, T(timeout_labels[cur_idx]), u, accent);
    row_y = y + cp + 24 * u;
    span = w - 2 * cp;
    seg_gap = ui_radius(ui);
    seg_w = (span - seg_gap * (TIMEOUT_STOPS - 1)) / TIMEOUT_STOPS;
    ui->timeout_x0 = inner_x;
    ui->timeout_x1 = right;
    ui->timeout_y = row_y;
    ui->timeout_h = th;
    ui->timeout_rect.x = inner_x;
    ui->timeout_rect.y = row_y;
    ui->timeout_rect.w = span;
    ui->timeout_rect.h = th + 8 * u + 16 * ls;
    for (i = 0; i < TIMEOUT_STOPS; i++) {
        int sx = inner_x + i * (seg_w + seg_gap);
        uint32_t sc = (i == cur_idx) ? theme_col(g, &fb_theme.accent) :
                                      theme_col(g, &fb_theme.track_off);
        gfx_round_rect(g, sx, row_y, seg_w, th, ui_radius(ui), sc);
        text_center(g, sx + seg_w / 2, row_y + th + 8 * u,
                    T(timeout_labels[i]), ls, i == cur_idx ? fg : dim);
    }
    y += card_h + gap;

    /* bar height card */
    r.x = x0; r.y = y; r.w = w; r.h = 68 * u;
    ui->set_card[2] = r;
    ui_kit_card(ui, g, &r, bar_active);
    gfx_text(g, inner_x, y + cp, T("bar height"), u, fg);
    {
        int pct = ui->bar_height;
        if (pct < BAR_HEIGHT_MIN) pct = BAR_HEIGHT_MIN;
        if (pct > BAR_HEIGHT_MAX) pct = BAR_HEIGHT_MAX;
        snprintf(val, sizeof(val), "%d%%", pct);
        gfx_text(g, right - gfx_text_width(val, u), y + cp, val, u, accent);
    }
    row_y = y + cp + 24 * u;
    ui->bar_minus_rect.x = inner_x;
    ui->bar_minus_rect.y = row_y;
    ui->bar_minus_rect.w = th;
    ui->bar_minus_rect.h = th;
    ui->bar_plus_rect.x = right - th;
    ui->bar_plus_rect.y = row_y;
    ui->bar_plus_rect.w = th;
    ui->bar_plus_rect.h = th;
    ui_kit_button(ui, g, &ui->bar_minus_rect, "-",
                ui->active_ctl == CTL_BAR_MINUS);
    ui_kit_button(ui, g, &ui->bar_plus_rect, "+",
                ui->active_ctl == CTL_BAR_PLUS);
    track_x0 = inner_x + th + 12 * u;
    track_x1 = right - th - 12 * u;
    ui->bar_slider_x0 = track_x0;
    ui->bar_slider_x1 = track_x1;
    ui->bar_slider_rect.x = track_x0;
    ui->bar_slider_rect.y = row_y;
    ui->bar_slider_rect.w = track_x1 - track_x0;
    ui->bar_slider_rect.h = th;
    track_w = track_x1 - track_x0;
    knob_x = track_x0;
    if (track_w > th)
        knob_x = track_x0 + (track_w - th) *
                           (ui->bar_height - BAR_HEIGHT_MIN) /
                           (BAR_HEIGHT_MAX - BAR_HEIGHT_MIN);
    fillw = knob_x + th - track_x0;
    ui_kit_slider(g, track_x0, row_y, track_w, th, fillw, knob_x,
                     u, theme_col(g, &fb_theme.bright));
    y += 68 * u + gap;

    /* status bar margin card */
    r.x = x0; r.y = y; r.w = w; r.h = 68 * u;
    ui->set_card[3] = r;
    ui_kit_card(ui, g, &r, margin_active);
    gfx_text(g, inner_x, y + cp, T("status margin"), u, fg);
    snprintf(val, sizeof(val), "L%d%% R%d%%", ui->status_margin_left,
             ui->status_margin_right);
    gfx_text(g, right - gfx_text_width(val, u), y + cp, val, u, accent);
    row_y = y + cp + 24 * u;
    ui->margin_left_minus.x = inner_x;
    ui->margin_left_minus.y = row_y;
    ui->margin_left_minus.w = th;
    ui->margin_left_minus.h = th;
    ui->margin_left_plus.x = inner_x + th + 4 * u;
    ui->margin_left_plus.y = row_y;
    ui->margin_left_plus.w = th;
    ui->margin_left_plus.h = th;
    ui->margin_right_plus.x = right - th;
    ui->margin_right_plus.y = row_y;
    ui->margin_right_plus.w = th;
    ui->margin_right_plus.h = th;
    ui->margin_right_minus.x = right - 2 * th - 4 * u;
    ui->margin_right_minus.y = row_y;
    ui->margin_right_minus.w = th;
    ui->margin_right_minus.h = th;
    ui_kit_button(ui, g, &ui->margin_left_minus, "-",
                ui->active_ctl == CTL_MARGIN_L_MINUS);
    ui_kit_button(ui, g, &ui->margin_left_plus, "+",
                ui->active_ctl == CTL_MARGIN_L_PLUS);
    ui_kit_button(ui, g, &ui->margin_right_minus, "-",
                ui->active_ctl == CTL_MARGIN_R_MINUS);
    ui_kit_button(ui, g, &ui->margin_right_plus, "+",
                ui->active_ctl == CTL_MARGIN_R_PLUS);

    track_x0 = inner_x + 2 * th + 4 * u + 8 * u;
    track_x1 = right - 2 * th - 4 * u - 8 * u;
    if (track_x1 <= track_x0 + th) {
        track_x0 = inner_x;
        track_x1 = right;
    }
    ui->margin_slider_x0 = track_x0;
    ui->margin_slider_x1 = track_x1;
    ui->margin_slider_rect.x = track_x0;
    ui->margin_slider_rect.y = row_y;
    ui->margin_slider_rect.w = track_x1 - track_x0;
    ui->margin_slider_rect.h = th;
    track_w = track_x1 - track_x0;
    gfx_round_rect(g, track_x0, row_y, track_w, th, ui_radius(ui),
                   theme_col(g, &fb_theme.track));
    if (track_w > th) {
        int half = (track_w - th) / 2;
        int lk = track_x0 + half * ui->status_margin_left /
                             STATUS_MARGIN_MAX;
        int rk = track_x1 - th - half * ui->status_margin_right /
                                    STATUS_MARGIN_MAX;
        int lw = lk + th - track_x0;
        int rw = track_x1 - rk;
        if (lw > 0)
            gfx_round_rect(g, track_x0, row_y, lw, th, ui_radius(ui),
                           theme_col(g, &fb_theme.accent));
        if (rw > 0)
            gfx_round_rect(g, rk, row_y, rw, th, ui_radius(ui),
                           theme_col(g, &fb_theme.accent));
        gfx_round_rect(g, lk, row_y, th, th, ui_radius(ui),
                       theme_col(g, &fb_theme.bright));
        gfx_round_rect(g, rk, row_y, th, th, ui_radius(ui),
                       theme_col(g, &fb_theme.bright));
    }
    y += 68 * u + gap;

    /* accent colour card */
    r.x = x0; r.y = y; r.w = w; r.h = 68 * u;
    ui->set_card[4] = r;
    ui_kit_card(ui, g, &r, theme_active);
    gfx_text(g, inner_x, y + cp, T("accent"), u, fg);
    gfx_text(g, right - gfx_text_width(T(theme_accent_name(theme_accent_index())), u),
             y + cp, T(theme_accent_name(theme_accent_index())), u, accent);
    row_y = y + cp + 24 * u;
    ui->theme_minus_rect.x = inner_x;
    ui->theme_minus_rect.y = row_y;
    ui->theme_minus_rect.w = th;
    ui->theme_minus_rect.h = th;
    ui->theme_plus_rect.x = right - th;
    ui->theme_plus_rect.y = row_y;
    ui->theme_plus_rect.w = th;
    ui->theme_plus_rect.h = th;
    ui_kit_button(ui, g, &ui->theme_minus_rect, "-",
                ui->active_ctl == CTL_THEME_MINUS);
    ui_kit_button(ui, g, &ui->theme_plus_rect, "+",
                ui->active_ctl == CTL_THEME_PLUS);
    if (right - th - 12 * u > inner_x + th + 12 * u)
        gfx_round_rect(g, inner_x + th + 12 * u, row_y,
                       right - th - inner_x - 2 * th - 24 * u, th,
                       ui_radius(ui), theme_col(g, &fb_theme.accent));
}

static int wrapped_line_count(const char *s, int maxw, int scale)
{
    char buf[384];
    size_t len = strlen(s), pos = 0;
    int lines = 0;

    while (pos < len) {
        size_t best = pos, i = pos;
        while (i < len) {
            size_t j = i;
            while (j < len && s[j] == ' ')
                j++;
            while (j < len && s[j] != ' ')
                j++;
            if (j == i || j - pos >= sizeof(buf))
                break;
            memcpy(buf, s + pos, j - pos);
            buf[j - pos] = 0;
            if (gfx_text_width(buf, scale) > maxw)
                break;
            best = j;
            i = j;
        }
        if (best == pos) {
            size_t k = pos;
            while (k < len) {
                size_t n = utf8_index_next(s, k, len);
                if (n - pos >= sizeof(buf))
                    break;
                memcpy(buf, s + pos, n - pos);
                buf[n - pos] = 0;
                if (gfx_text_width(buf, scale) > maxw)
                    break;
                k = n;
            }
            best = k;
            if (best <= pos)
                best = utf8_index_next(s, pos, len);
        }
        lines++;
        pos = best;
        while (pos < len && s[pos] == ' ')
            pos++;
    }
    return lines ? lines : 1;
}

static void render_settings_system(struct Ui *ui, struct Gfx *g)
{
    int u = ui->u;
    int x0 = 16 * u, cp = 10 * u;
    int w = ui->w - 2 * x0;
    int y = ui->status_h + ui->header_h + 24 * u;
    int fs = max_int(1, u);
    int avail = ui->sys.bright.available;
    int i, n = 0, lines_n = 0, card_h;
    char lines[10][320];
    struct Rect r;
    uint32_t dim = theme_col(g, &fb_theme.dim);

    snprintf(lines[n++], sizeof(lines[0]), T("display  %dx%d %dbpp  %.31s"),
             ui->hw.fb_w, ui->hw.fb_h, ui->hw.fb_bpp, ui->hw.fb_id);
    if (ui->hw.touch_present)
        snprintf(lines[n++], sizeof(lines[0]), T("touch    %.63s  %.79s"),
                 ui->hw.touch_path, ui->hw.touch_name);
    else
        snprintf(lines[n++], sizeof(lines[0]), "%s", T("touch    none"));
    if (ui->sys.bat.present && ui->sys.bat.percent >= 0)
        snprintf(lines[n++], sizeof(lines[0]), T("battery  %d%% %.23s"),
                 ui->sys.bat.percent, T(ui->sys.bat.status));
    else if (ui->sys.bat.present)
        snprintf(lines[n++], sizeof(lines[0]), "%s", T("battery  present"));
    else
        snprintf(lines[n++], sizeof(lines[0]), "%s", T("battery  not present"));
    if (avail) {
        const char *bp = ui->sys.bright.path;
        if (strncmp(bp, "/sys/class/", 11) == 0)
            bp += 11;
        snprintf(lines[n++], sizeof(lines[0]), T("backlight %.200s"), bp);
    } else {
        snprintf(lines[n++], sizeof(lines[0]), "%s", T("backlight unavailable"));
    }
    if (ui->sys.has_ip)
        snprintf(lines[n++], sizeof(lines[0]), T("network  %.15s %.15s"),
                 ui->sys.ifname, ui->sys.ip);
    else
        snprintf(lines[n++], sizeof(lines[0]), "%s", T("network  none"));

    for (i = 0; i < n; i++)
        lines_n += wrapped_line_count(lines[i], w - 2 * cp, fs);
    card_h = 2 * cp + lines_n * 20 * fs;
    r.x = x0; r.y = y; r.w = w; r.h = card_h;
    ui_kit_card(ui, g, &r, 0);
    y += cp;
    for (i = 0; i < n; i++)
        y = draw_wrapped(g, x0 + cp, y, w - 2 * cp, lines[i], fs, dim);
}

static void render_settings(struct Ui *ui, struct Gfx *g)
{
    const char *title = ui->wifi_hidden_mode ? T("hidden network") :
                        ui->settings_page == 1 ? T("display") :
                        ui->settings_page == 2 ? T("system") :
                        ui->settings_page == 3 ? T("wifi") : T("setting");

    gfx_fill(g, 0, ui->status_h, ui->w, ui->h - ui->status_h,
             theme_col(g, &fb_theme.bg));
    ui_kit_header(ui, g, title, 0);
    if (ui->settings_page == 1)
        render_settings_display(ui, g);
    else if (ui->settings_page == 2)
        render_settings_system(ui, g);
    else if (ui->settings_page == 3)
        render_settings_wifi(ui, g);
    else
        render_settings_root(ui, g);
}

static void draw_power_menu(struct Ui *ui, struct Gfx *g)
{
    int u = ui->u, w = ui->w, h = ui->h;
    int bw = w * 82 / 100;
    int pad = 16 * u, gap = 10 * u;
    int btn_h = 28 * u;
    int bfs = max_int(1, u + (u >= 2 ? 1 : 0));
    int title_h = 16 * bfs;
    int box_h, x, y, by;
    uint32_t fg = theme_col(g, &fb_theme.bright);

    gfx_fill(g, 0, 0, w, h, col(g, 8, 12, 18));
    if (ui->power_menu == 1) {
        static const char *const labels[4] = {
            "lock", "screen off", "reboot", "power off"
        };
        int i;
        int lock_disabled = !ui->lockscreen_enabled || ui->screen == SCR_LOCK;
        int sq = (bw - 2 * pad - gap) / 2;
        int show_exit = ui->stop_android;
        int exit_h = show_exit ? max_int(20 * u, sq / 3) : 0;
        static const int styles[4] = { 0, 0, 1, 2 };

        box_h = 2 * pad + title_h + gap + 2 * sq + gap +
                (show_exit ? exit_h + gap : 0);
        x = (w - bw) / 2;
        y = (h - box_h) / 2;
        ui->pwr_panel.x = x;
        ui->pwr_panel.y = y;
        ui->pwr_panel.w = bw;
        ui->pwr_panel.h = box_h;
        ui->pwr_exit.x = ui->pwr_exit.y = 0;
        ui->pwr_exit.w = ui->pwr_exit.h = 0;
        gfx_round_rect(g, x, y, bw, box_h, ui_radius(ui), theme_col(g, &fb_theme.panel));
        text_center(g, w / 2, y + pad, T("power"), bfs, fg);
        by = y + pad + title_h + gap;
        for (i = 0; i < 4; i++) {
            int col = i % 2;
            ui->pwr_btn[i].x = x + pad + col * (sq + gap);
            ui->pwr_btn[i].y = by + (i / 2) * (sq + gap);
            ui->pwr_btn[i].w = sq;
            ui->pwr_btn[i].h = sq;
            ui_kit_power_button_square(ui, g, &ui->pwr_btn[i], T(labels[i]),
                              i == 0 && lock_disabled, styles[i],
                              ui->active_ctl == CTL_PWR_BTN &&
                              ui->active_key == i);
        }
        if (show_exit) {
            ui->pwr_exit.x = x + pad;
            ui->pwr_exit.y = by + 2 * sq + 2 * gap;
            ui->pwr_exit.w = bw - 2 * pad;
            ui->pwr_exit.h = exit_h;
            ui_kit_power_button(ui, g, &ui->pwr_exit, T("exit"), 0, 0,
                                ui->active_ctl == CTL_PWR_BTN &&
                                ui->active_key == 4);
        }
    } else {
        const char *q = ui->power_menu == 2 ? T("reboot?") : T("power off?");
        int btn_w;

        box_h = 2 * pad + title_h + gap + btn_h;
        x = (w - bw) / 2;
        y = (h - box_h) / 2;
        ui->pwr_panel.x = x;
        ui->pwr_panel.y = y;
        ui->pwr_panel.w = bw;
        ui->pwr_panel.h = box_h;
        gfx_round_rect(g, x, y, bw, box_h, ui_radius(ui), theme_col(g, &fb_theme.panel));
        text_center(g, w / 2, y + pad, q, bfs, fg);
        by = y + pad + title_h + gap;
        btn_w = (bw - 2 * pad - gap) / 2;
        ui->pwr_cancel.x = x + pad;
        ui->pwr_cancel.y = by;
        ui->pwr_cancel.w = btn_w;
        ui->pwr_cancel.h = btn_h;
        ui->pwr_ok.x = x + pad + btn_w + gap;
        ui->pwr_ok.y = by;
        ui->pwr_ok.w = btn_w;
        ui->pwr_ok.h = btn_h;
        ui_kit_power_button(ui, g, &ui->pwr_cancel, T("cancel"), 0, 0,
                          ui->active_ctl == CTL_PWR_CANCEL);
        ui_kit_power_button(ui, g, &ui->pwr_ok, T("confirm"), 0, 1,
                          ui->active_ctl == CTL_PWR_OK);
    }
}

void ui_render(struct Ui *ui, struct Gfx *g)
{
    if (gfx_intersects(g, 0, ui->status_h, ui->w, ui->h - ui->status_h)) {
        switch (ui->screen) {
        case SCR_TERM:
            terminal_render(ui, g);
            break;
        case SCR_SETTINGS:
            render_settings(ui, g);
            break;
        case SCR_LOCK:
            render_lock(ui, g);
            break;
        case SCR_HOME:
        default:
            render_home(ui, g);
            break;
        }
    }
    if (gfx_intersects(g, 0, 0, ui->w, ui->status_h))
        draw_status(ui, g);
    if (ui->power_menu)
        draw_power_menu(ui, g);
    if (ui->tab_close_confirm)
        terminal_render_tab_close_confirm(ui, g);
}

static void set_brightness_raw(struct Ui *ui, int raw)
{
    int max;

    if (!ui->sys.bright.available)
        return;
    max = ui->sys.bright.max > 0 ? ui->sys.bright.max : 1;
    /* Keep at least 1: a completely black panel is impossible to recover
     * from with touch-only input. */
    if (raw < 1)
        raw = 1;
    if (raw > max)
        raw = max;
    if (raw == ui->sys.bright.raw)
        return;
    sysinfo_set_brightness_raw(&ui->sys, raw);
    if (ui->screen == SCR_SETTINGS && ui->settings_page == 1)
        mark_display_card(ui, 0);
}

static void set_brightness_from_x(struct Ui *ui, int x)
{
    int span = ui->slider_x1 - ui->slider_x0;
    int max = ui->sys.bright.max;
    int raw;

    if (span <= 0)
        return;
    if (x < ui->slider_x0)
        x = ui->slider_x0;
    if (x > ui->slider_x1)
        x = ui->slider_x1;
    if (max <= 1)
        raw = 1;
    else
        raw = 1 + (x - ui->slider_x0) * (max - 1) / span;
    set_brightness_raw(ui, raw);
}

static void set_bar_height(struct Ui *ui, int percent)
{
    int bh;

    if (percent < BAR_HEIGHT_MIN)
        percent = BAR_HEIGHT_MIN;
    if (percent > BAR_HEIGHT_MAX)
        percent = BAR_HEIGHT_MAX;
    if (percent == ui->bar_height)
        return;
    ui->bar_height = percent;
    bh = max_int(30, ui->h * percent / 100);
    ui->status_h = ui->header_h = ui->tab_h = bh;
    terminal_calc_geom(ui);
    ui_mark_all(ui);
}

void ui_set_bar_height(struct Ui *ui, int percent)
{
    set_bar_height(ui, percent);
}

static void set_bar_height_from_x(struct Ui *ui, int x)
{
    int span = ui->bar_slider_x1 - ui->bar_slider_x0;

    if (span <= 0)
        return;
    if (x < ui->bar_slider_x0)
        x = ui->bar_slider_x0;
    if (x > ui->bar_slider_x1)
        x = ui->bar_slider_x1;
    set_bar_height(ui, BAR_HEIGHT_MIN +
                          (x - ui->bar_slider_x0) *
                          (BAR_HEIGHT_MAX - BAR_HEIGHT_MIN) / span);
}

static int timeout_index(int sec)
{
    int i;
    for (i = 0; i < TIMEOUT_STOPS; i++) {
        if (timeout_stops[i] == sec)
            return i;
    }
    return 1;    /* default 1 minute */
}

static void set_off_timeout(struct Ui *ui, int sec)
{
    if (ui->off_timeout == sec)
        return;
    ui->off_timeout = sec;
    if (ui->screen == SCR_SETTINGS && ui->settings_page == 1)
        mark_display_card(ui, 1);
}

static int margin_half_span(const struct Ui *ui)
{
    int span = ui->margin_slider_x1 - ui->margin_slider_x0;
    int th = SLIDER_TH_U * ui->u;

    if (span <= th)
        return 0;
    return (span - th) / 2;
}

static int margin_knob_x(const struct Ui *ui, int side)
{
    int th = SLIDER_TH_U * ui->u;
    int half = margin_half_span(ui);

    if (side == 0)
        return ui->margin_slider_x0 + half * ui->status_margin_left /
                                      STATUS_MARGIN_MAX;
    return ui->margin_slider_x1 - th - half * ui->status_margin_right /
                                   STATUS_MARGIN_MAX;
}

static int margin_pick_side(const struct Ui *ui, int x)
{
    int th = SLIDER_TH_U * ui->u;
    int lx = margin_knob_x(ui, 0) + th / 2;
    int rx = margin_knob_x(ui, 1) + th / 2;
    int dl = abs(x - lx), dr = abs(x - rx);

    if (dl != dr)
        return dl < dr ? 0 : 1;
    return x < (ui->margin_slider_x0 + ui->margin_slider_x1) / 2 ? 0 : 1;
}

static void set_status_margin_side(struct Ui *ui, int side, int percent)
{
    if (percent < STATUS_MARGIN_MIN)
        percent = STATUS_MARGIN_MIN;
    if (percent > STATUS_MARGIN_MAX)
        percent = STATUS_MARGIN_MAX;
    if (side == 0) {
        if (percent == ui->status_margin_left)
            return;
        ui->status_margin_left = percent;
    } else {
        if (percent == ui->status_margin_right)
            return;
        ui->status_margin_right = percent;
    }
    ui_mark_dirty(ui, 0, 0, ui->w, ui->status_h);
    if (ui->screen == SCR_SETTINGS && ui->settings_page == 1)
        mark_display_card(ui, 3);
}

static void set_status_margin_from_x(struct Ui *ui, int side, int x)
{
    int th = SLIDER_TH_U * ui->u;
    int half = margin_half_span(ui);
    int percent;

    if (half <= 0)
        return;
    if (side == 0) {
        int knob_x = x - th / 2;
        if (knob_x < ui->margin_slider_x0)
            knob_x = ui->margin_slider_x0;
        percent = (knob_x - ui->margin_slider_x0) *
                  STATUS_MARGIN_MAX / half;
    } else {
        int knob_x = x - th / 2;
        int max_x = ui->margin_slider_x1 - th;
        if (knob_x > max_x)
            knob_x = max_x;
        percent = (max_x - knob_x) * STATUS_MARGIN_MAX / half;
    }
    set_status_margin_side(ui, side, percent);
}

static void theme_step(struct Ui *ui, int dir)
{
    int idx = theme_accent_index();
    int next;

    if (idx < 0)
        next = dir > 0 ? 0 : THEME_ACCENT_COUNT - 1;
    else
        next = (idx + dir + THEME_ACCENT_COUNT) % THEME_ACCENT_COUNT;
    theme_set_accent_index(next);
    if (ui->persist)
        config_update_theme_accent(theme_accent_rgb());
    ui_mark_all(ui);
}

static void set_timeout_from_x(struct Ui *ui, int x)
{
    int span = ui->timeout_x1 - ui->timeout_x0;
    int idx;

    if (span <= 0)
        return;
    if (x < ui->timeout_x0)
        x = ui->timeout_x0;
    if (x > ui->timeout_x1)
        x = ui->timeout_x1;
    idx = (x - ui->timeout_x0) * TIMEOUT_STOPS / span;
    if (idx >= TIMEOUT_STOPS)
        idx = TIMEOUT_STOPS - 1;
    set_off_timeout(ui, timeout_stops[idx]);
}

static void power_menu_select(struct Ui *ui, int x, int y)
{
    int ctl = CTL_NONE, key = -1;

    if (!rect_contains(&ui->pwr_panel, x, y)) {
        ctl = CTL_PWR_OUTSIDE;
    } else if (ui->power_menu == 1) {
        int i;
        int lock_disabled = !ui->lockscreen_enabled || ui->screen == SCR_LOCK;
        for (i = 0; i < 4; i++) {
            if (!rect_contains(&ui->pwr_btn[i], x, y))
                continue;
            if (i == 0 && lock_disabled)
                continue;
            ctl = CTL_PWR_BTN;
            key = i;
            break;
        }
        if (ctl == CTL_NONE && ui->stop_android &&
            rect_contains(&ui->pwr_exit, x, y)) {
            ctl = CTL_PWR_BTN;
            key = 4;
        }
    } else {
        if (rect_contains(&ui->pwr_cancel, x, y))
            ctl = CTL_PWR_CANCEL;
        else if (rect_contains(&ui->pwr_ok, x, y))
            ctl = CTL_PWR_OK;
    }
    if (ctl != ui->active_ctl || key != ui->active_key) {
        ui->active_ctl = ctl;
        ui->active_key = key;
        ui_mark_all(ui);
    }
}

static void power_menu_commit(struct Ui *ui)
{
    int ctl = ui->active_ctl, key = ui->active_key;

    if (ctl == CTL_PWR_OUTSIDE) {
        ui->power_menu = 0;
        ui_mark_all(ui);
    } else if (ctl == CTL_PWR_BTN) {
        if (key == 0) {
            if (ui->lockscreen_enabled && ui->screen != SCR_LOCK) {
                relock_now(ui);
                ui->dimmed = 0;
                ui->saved_brightness = 0;
                ui->last_activity_ms = ui_now_ms();
            }
            ui->power_menu = 0;
            ui_mark_all(ui);
        } else if (key == 1) {
            enter_screen_off(ui);
        } else if (key == 4) {
            ui->power_action = 3;
            ui->power_menu = 0;
            ui_mark_all(ui);
        } else if (key == 2 || key == 3) {
            ui->power_menu = (key == 2) ? 2 : 3;
            ui_mark_all(ui);
        }
    } else if (ctl == CTL_PWR_CANCEL) {
        ui->power_menu = 0;
        ui_mark_all(ui);
    } else if (ctl == CTL_PWR_OK) {
        ui->power_action = (ui->power_menu == 2) ? 1 : 2;
        ui->power_menu = 0;
        ui_mark_all(ui);
    }
    ui->active_ctl = CTL_NONE;
    ui->active_key = -1;
}

static int icon_index_at(struct Ui *ui, int x, int y)
{
    return home_hit(ui, x, y);
}

void ui_touch_down(struct Ui *ui, int x, int y)
{
    ui->last_activity_ms = ui_now_ms();
    ui->active_ctl = CTL_NONE;
    ui->active_key = -1;
    ui->slider_drag = 0;
    ui->timeout_drag = 0;
    ui->term_scroll_drag = 0;
    ui->term_sb_drag = 0;
    ui->term_sb_grab = 0;
    ui->wifi_scroll_drag = 0;

    /* Screen is blanked: two taps within WAKE_DOUBLE_TAP_MS are needed.
     * The first tap only arms the wake; the second wakes to the lock
     * screen without pressing or dragging anything. */
    if (ui->screen_off) {
        long long now = ui_now_ms();

        if (!ui->double_tap_wake) {
            ui->wake_tap_armed = 0;
            ui->wake_touch_active = 0;
            return;
        }
        if (ui->wake_tap_armed && now - ui->wake_tap_ms <= WAKE_DOUBLE_TAP_MS) {
            wake_screen(ui);
            return;
        }
        ui->wake_tap_armed = 0;   /* stale first tap, if any */
        ui->wake_touch_active = 1;
        ui->wake_start_x = x;
        ui->wake_start_y = y;
        return;
    }

    /* The pre-off dim/lock screen is still on: the first touch restores
     * the previous brightness and can continue as a normal lock touch. */
    if (ui->dimmed) {
        if (ui->sys.bright.available && ui->saved_brightness > 0)
            sysinfo_set_brightness_raw(&ui->sys, ui->saved_brightness);
        ui->dimmed = 0;
        ui->saved_brightness = 0;
    }

    if (ui->power_menu) {
        power_menu_select(ui, x, y);
        return;
    }
    if (ui->tab_close_confirm) {
        terminal_touch_down(ui, x, y);
        return;
    }
    if (rect_contains(&ui->batt_rect, x, y)) {
        ui->active_ctl = CTL_BATTERY;
        return;
    }

    if (ui->screen == SCR_LOCK) {
        int knob_x, th = ui->lock_track_h, travel = ui->lock_track_w - th;
        int hit_x0, hit_x1, hit_y0, hit_y1;

        knob_x = ui->lock_track_x + travel * ui->lock_progress / 100;
        /* Only the handle starts a drag; keep a generous hit box. */
        hit_x0 = knob_x - th / 2;
        hit_x1 = knob_x + th + th / 2;
        hit_y0 = ui->lock_track_y - th / 2;
        hit_y1 = ui->lock_track_y + th + th / 2;
        if (x >= hit_x0 && x <= hit_x1 && y >= hit_y0 && y <= hit_y1) {
            ui->active_ctl = CTL_LOCK;
            ui->lock_drag = 1;
            ui->lock_grab_dx = x - (knob_x + th / 2);
        }
        return;
    }

    if (ui->screen == SCR_HOME) {
        int i = icon_index_at(ui, x, y);
        if (i >= 0) {
            ui->active_ctl = CTL_ICON;
            ui->active_key = i;
            mark_home_icon(ui, i);
        }
        return;
    }

    if (ui->screen == SCR_TERM) {
        terminal_touch_down(ui, x, y);
        return;
    }

    /* settings */
    if (rect_contains(&ui->back_rect, x, y)) {
        ui->active_ctl = CTL_BACK;
        ui_mark_all(ui);
        return;
    }
    if (ui->settings_page == 0) {
        if (rect_contains(&ui->wifi_switch_rect, x, y)) {
            ui->active_ctl = CTL_WIFI_SWITCH;
            ui_mark_all(ui);
        } else if (rect_contains(&ui->set_root_wifi, x, y)) {
            ui->active_ctl = CTL_SET_WIFI;
            ui_mark_all(ui);
        } else if (rect_contains(&ui->set_root_display, x, y)) {
            ui->active_ctl = CTL_SET_DISPLAY;
            ui_mark_all(ui);
#if CONFIG_LANG_ZH_CN
        } else if (rect_contains(&ui->set_root_language, x, y)) {
            ui->active_ctl = CTL_SET_LANGUAGE;
            ui_mark_all(ui);
#endif
        } else if (rect_contains(&ui->set_root_lock, x, y) ||
                   rect_contains(&ui->lock_switch_rect, x, y)) {
            ui->active_ctl = CTL_LOCKSWITCH;
            ui_mark_all(ui);
        } else if (rect_contains(&ui->set_root_dt2w, x, y) ||
                   rect_contains(&ui->dt2w_switch_rect, x, y)) {
            ui->active_ctl = CTL_DT2W_SWITCH;
            ui_mark_all(ui);
        } else if (rect_contains(&ui->set_root_system, x, y)) {
            ui->active_ctl = CTL_SET_SYSTEM;
            ui_mark_all(ui);
        }
        return;
    }
    if (ui->settings_page == 3) {
        int i;
        if (ui->wifi_pass_mode) {
            int key = keyboard_key_at(ui, x, y);
            if (key >= 0) {
                ui->active_ctl = CTL_KEY;
                ui->active_key = key;
                ui_mark_all(ui);
            }
            return;
        }
        if (ui->wifi_hidden_mode) {
            int key;
            if (rect_contains(&ui->wifi_hidden_ssid_rect, x, y)) {
                ui->wifi_hidden_focus = 0;
                ui->active_ctl = CTL_NONE;
                ui_mark_all(ui);
                return;
            }
            if (ui->wifi_hidden_secure &&
                rect_contains(&ui->wifi_hidden_pass_rect, x, y)) {
                ui->wifi_hidden_focus = 1;
                ui->active_ctl = CTL_NONE;
                ui_mark_all(ui);
                return;
            }
            for (i = 0; i < 2; i++) {
                if (rect_contains(&ui->wifi_hidden_sec_rect[i], x, y)) {
                    ui->active_ctl = CTL_WIFI_HIDDEN_SEC;
                    ui->active_key = i;
                    ui_mark_all(ui);
                    return;
                }
            }
            if (rect_contains(&ui->wifi_hidden_connect_rect, x, y)) {
                ui->active_ctl = CTL_WIFI_HIDDEN_CONNECT;
                ui_mark_all(ui);
                return;
            }
            key = keyboard_key_at(ui, x, y);
            if (key >= 0) {
                ui->active_ctl = CTL_KEY;
                ui->active_key = key;
                ui_mark_all(ui);
            }
            return;
        }
        if (rect_contains(&ui->wifi_page_switch_rect, x, y)) {
            ui->active_ctl = CTL_WIFI_SWITCH;
            ui_mark_all(ui);
            return;
        }
        for (i = 0; i < WIFI_BACKEND_COUNT; i++) {
            if (rect_contains(&ui->wifi_backend_rect[i], x, y)) {
                ui->active_ctl = CTL_WIFI_BACKEND;
                ui->active_key = i;
                ui_mark_all(ui);
                return;
            }
        }
        if (rect_contains(&ui->wifi_hidden_rect, x, y)) {
            ui->active_ctl = CTL_WIFI_HIDDEN;
            ui_mark_all(ui);
            return;
        }
        if (rect_contains(&ui->wifi_scan_rect, x, y)) {
            ui->active_ctl = CTL_WIFI_SCAN;
            ui_mark_all(ui);
            return;
        }
        if (ui->wifi_scroll_max > 0 &&
            rect_contains(&ui->wifi_scrollbar_rect, x, y)) {
            ui->active_ctl = CTL_WIFI_SCROLLBAR;
            ui->wifi_scroll_drag = 1;
            if (rect_contains(&ui->wifi_scroll_thumb_rect, x, y))
                ui->wifi_scroll_grab = y - ui->wifi_scroll_thumb_rect.y;
            else {
                ui->wifi_scroll_grab = ui->wifi_scroll_thumb_rect.h / 2;
                wifi_scroll_to(ui, y - ui->wifi_scroll_grab);
            }
            ui_mark_all(ui);
            return;
        }
        for (i = 0; i < ui->wifi_count && i < WIFI_MAX_NETWORKS; i++) {
            if (rect_contains(&ui->wifi_net_rect[i], x, y)) {
                ui->active_ctl = CTL_WIFI_NET;
                ui->active_key = i;
                ui->wifi_net_press_ms = ui_now_ms();
                ui_mark_all(ui);
                return;
            }
        }
        return;
    }
    if (ui->settings_page != 1)
        return;
    if (rect_contains(&ui->br_minus_rect, x, y)) {
        ui->active_ctl = CTL_BR_MINUS;
        mark_display_card(ui, 0);
        return;
    }
    if (rect_contains(&ui->br_plus_rect, x, y)) {
        ui->active_ctl = CTL_BR_PLUS;
        mark_display_card(ui, 0);
        return;
    }
    if (rect_contains(&ui->slider_rect, x, y)) {
        ui->active_ctl = CTL_SLIDER;
        ui->slider_drag = 1;
        set_brightness_from_x(ui, x);
        mark_display_card(ui, 0);
        return;
    }
    if (rect_contains(&ui->timeout_rect, x, y)) {
        ui->active_ctl = CTL_TIMEOUT;
        ui->timeout_drag = 1;
        set_timeout_from_x(ui, x);
        mark_display_card(ui, 1);
        return;
    }
    if (rect_contains(&ui->bar_minus_rect, x, y)) {
        ui->active_ctl = CTL_BAR_MINUS;
        mark_display_card(ui, 2);
        return;
    }
    if (rect_contains(&ui->bar_plus_rect, x, y)) {
        ui->active_ctl = CTL_BAR_PLUS;
        mark_display_card(ui, 2);
        return;
    }
    if (rect_contains(&ui->bar_slider_rect, x, y)) {
        ui->active_ctl = CTL_BAR_SLIDER;
        set_bar_height_from_x(ui, x);
        mark_display_card(ui, 2);
        return;
    }
    if (rect_contains(&ui->margin_left_minus, x, y)) {
        ui->active_ctl = CTL_MARGIN_L_MINUS;
        mark_display_card(ui, 3);
        return;
    }
    if (rect_contains(&ui->margin_left_plus, x, y)) {
        ui->active_ctl = CTL_MARGIN_L_PLUS;
        mark_display_card(ui, 3);
        return;
    }
    if (rect_contains(&ui->margin_right_minus, x, y)) {
        ui->active_ctl = CTL_MARGIN_R_MINUS;
        mark_display_card(ui, 3);
        return;
    }
    if (rect_contains(&ui->margin_right_plus, x, y)) {
        ui->active_ctl = CTL_MARGIN_R_PLUS;
        mark_display_card(ui, 3);
        return;
    }
    if (rect_contains(&ui->margin_slider_rect, x, y)) {
        int side = margin_pick_side(ui, x);
        ui->active_ctl = CTL_MARGIN_SLIDER;
        ui->margin_drag_side = side;
        set_status_margin_from_x(ui, side, x);
        mark_display_card(ui, 3);
        return;
    }
    if (rect_contains(&ui->theme_minus_rect, x, y)) {
        ui->active_ctl = CTL_THEME_MINUS;
        mark_display_card(ui, 4);
        return;
    }
    if (rect_contains(&ui->theme_plus_rect, x, y)) {
        ui->active_ctl = CTL_THEME_PLUS;
        mark_display_card(ui, 4);
        return;
    }
}

void ui_touch_move(struct Ui *ui, int x, int y)
{
    ui->last_activity_ms = ui_now_ms();
    if (ui->screen_off) {
        if (ui->wake_touch_active &&
            (abs(x - ui->wake_start_x) > 60 * ui->u ||
             abs(y - ui->wake_start_y) > 60 * ui->u))
            ui->wake_touch_active = 0;  /* a drag, not the first tap */
        return;
    }
    if (ui->power_menu) {
        power_menu_select(ui, x, y);
        return;
    }
    if (terminal_touch_move(ui, x, y))
        return;
    switch (ui->active_ctl) {
    case CTL_LOCK: {
        int th = ui->lock_track_h;
        int travel = ui->lock_track_w - th;
        int knob_x, old_progress = ui->lock_progress;
        int target = x - ui->lock_grab_dx - th / 2;

        if (travel <= 0) {
            ui->lock_progress = 100;
            if (old_progress != 100)
                mark_lock_slider(ui);
            return;
        }
        knob_x = target;
        if (knob_x < ui->lock_track_x)
            knob_x = ui->lock_track_x;
        if (knob_x > ui->lock_track_x + travel)
            knob_x = ui->lock_track_x + travel;
        ui->lock_progress = (knob_x - ui->lock_track_x) * 100 / travel;
        if (ui->lock_progress != old_progress)
            mark_lock_slider(ui);
        return;
    }
    case CTL_SLIDER:
        if (ui->screen == SCR_SETTINGS)
            set_brightness_from_x(ui, x);
        return;
    case CTL_TIMEOUT:
        if (ui->screen == SCR_SETTINGS)
            set_timeout_from_x(ui, x);
        return;
    case CTL_ICON: {
        int old = ui->active_key;
        int i = icon_index_at(ui, x, y);
        if (i != old) {
            mark_home_icon(ui, old);
            ui->active_key = i;
            mark_home_icon(ui, i);
        }
        return;
    }
    case CTL_BACK:
        if (!rect_contains(&ui->back_rect, x, y)) {
            ui->active_ctl = CTL_NONE;
            ui_mark_all(ui);
        }
        return;
    case CTL_BATTERY:
        if (!rect_contains(&ui->batt_rect, x, y))
            ui->active_ctl = CTL_NONE;
        return;
    case CTL_BR_MINUS:
    case CTL_BR_PLUS: {
        int ctl = CTL_NONE;
        if (rect_contains(&ui->br_minus_rect, x, y))
            ctl = CTL_BR_MINUS;
        else if (rect_contains(&ui->br_plus_rect, x, y))
            ctl = CTL_BR_PLUS;
        if (ctl != ui->active_ctl) {
            ui->active_ctl = ctl;
            mark_display_card(ui, 0);
        }
        return;
    }
    case CTL_LOCKSWITCH:
        if (ui->screen == SCR_SETTINGS && ui->settings_page == 0 &&
            (rect_contains(&ui->set_root_lock, x, y) ||
             rect_contains(&ui->lock_switch_rect, x, y)))
            return;
        ui->active_ctl = CTL_NONE;
        return;
    case CTL_DT2W_SWITCH:
        if (ui->screen == SCR_SETTINGS && ui->settings_page == 0 &&
            (rect_contains(&ui->set_root_dt2w, x, y) ||
             rect_contains(&ui->dt2w_switch_rect, x, y)))
            return;
        ui->active_ctl = CTL_NONE;
        return;
    case CTL_WIFI_SWITCH:
        if (ui->settings_page == 0) {
            if (!rect_contains(&ui->wifi_switch_rect, x, y)) {
                ui->active_ctl = CTL_NONE;
                ui_mark_all(ui);
            }
        } else if (ui->settings_page == 3) {
            if (!rect_contains(&ui->wifi_page_switch_rect, x, y)) {
                ui->active_ctl = CTL_NONE;
                ui_mark_all(ui);
            }
        } else {
            ui->active_ctl = CTL_NONE;
            ui_mark_all(ui);
        }
        return;
    case CTL_WIFI_HIDDEN:
        if (!rect_contains(&ui->wifi_hidden_rect, x, y)) {
            ui->active_ctl = CTL_NONE;
            ui_mark_all(ui);
        }
        return;
    case CTL_WIFI_HIDDEN_SEC: {
        int i, found = -1;
        for (i = 0; i < 2; i++) {
            if (rect_contains(&ui->wifi_hidden_sec_rect[i], x, y)) {
                found = i;
                break;
            }
        }
        if (found < 0) {
            ui->active_ctl = CTL_NONE;
            ui->active_key = -1;
        } else if (found != ui->active_key) {
            ui->active_key = found;
        } else {
            return;
        }
        ui_mark_all(ui);
        return;
    }
    case CTL_WIFI_HIDDEN_CONNECT:
        if (!rect_contains(&ui->wifi_hidden_connect_rect, x, y)) {
            ui->active_ctl = CTL_NONE;
            ui_mark_all(ui);
        }
        return;
    case CTL_SET_WIFI:
        if (!rect_contains(&ui->set_root_wifi, x, y)) {
            ui->active_ctl = CTL_NONE;
            ui_mark_all(ui);
        }
        return;
    case CTL_WIFI_SCAN:
        if (!rect_contains(&ui->wifi_scan_rect, x, y)) {
            ui->active_ctl = CTL_NONE;
            ui_mark_all(ui);
        }
        return;
    case CTL_WIFI_BACKEND: {
        int i, found = -1;
        for (i = 0; i < WIFI_BACKEND_COUNT; i++) {
            if (rect_contains(&ui->wifi_backend_rect[i], x, y)) {
                found = i;
                break;
            }
        }
        if (found < 0) {
            ui->active_ctl = CTL_NONE;
            ui->active_key = -1;
        } else if (found != ui->active_key) {
            ui->active_key = found;
        } else {
            return;
        }
        ui_mark_all(ui);
        return;
    }
    case CTL_KEY: {
        int key = keyboard_key_at(ui, x, y);
        if (key != ui->active_key) {
            ui->active_key = key;
            ui_mark_all(ui);
        }
        return;
    }
    case CTL_WIFI_NET: {
        int i, found = -1;
        for (i = 0; i < ui->wifi_count && i < WIFI_MAX_NETWORKS; i++) {
            if (rect_contains(&ui->wifi_net_rect[i], x, y)) {
                found = i;
                break;
            }
        }
        if (found < 0)
            ui->active_ctl = CTL_NONE;
        else if (found != ui->active_key)
            ui->active_key = found;
        else
            return;
        ui_mark_all(ui);
        return;
    }
    case CTL_WIFI_SCROLLBAR:
        if (ui->wifi_scroll_drag)
            wifi_scroll_to(ui, y - ui->wifi_scroll_grab);
        return;
    case CTL_SET_DISPLAY:
        if (!rect_contains(&ui->set_root_display, x, y)) {
            ui->active_ctl = CTL_NONE;
            ui_mark_all(ui);
        }
        return;
    case CTL_SET_LANGUAGE:
#if CONFIG_LANG_ZH_CN
        if (!rect_contains(&ui->set_root_language, x, y)) {
            ui->active_ctl = CTL_NONE;
            ui_mark_all(ui);
        }
#else
        ui->active_ctl = CTL_NONE;
        ui_mark_all(ui);
#endif
        return;
    case CTL_SET_SYSTEM:
        if (!rect_contains(&ui->set_root_system, x, y)) {
            ui->active_ctl = CTL_NONE;
            ui_mark_all(ui);
        }
        return;
    case CTL_MARGIN_L_MINUS:
    case CTL_MARGIN_L_PLUS:
    case CTL_MARGIN_R_MINUS:
    case CTL_MARGIN_R_PLUS: {
        int ctl = CTL_NONE;
        if (rect_contains(&ui->margin_left_minus, x, y))
            ctl = CTL_MARGIN_L_MINUS;
        else if (rect_contains(&ui->margin_left_plus, x, y))
            ctl = CTL_MARGIN_L_PLUS;
        else if (rect_contains(&ui->margin_right_minus, x, y))
            ctl = CTL_MARGIN_R_MINUS;
        else if (rect_contains(&ui->margin_right_plus, x, y))
            ctl = CTL_MARGIN_R_PLUS;
        if (ctl != ui->active_ctl) {
            ui->active_ctl = ctl;
            mark_display_card(ui, 3);
        }
        return;
    }
    case CTL_MARGIN_SLIDER:
        if (ui->screen == SCR_SETTINGS && ui->settings_page == 1)
            set_status_margin_from_x(ui, ui->margin_drag_side, x);
        return;
    case CTL_THEME_MINUS:
    case CTL_THEME_PLUS: {
        int ctl = CTL_NONE;
        if (rect_contains(&ui->theme_minus_rect, x, y))
            ctl = CTL_THEME_MINUS;
        else if (rect_contains(&ui->theme_plus_rect, x, y))
            ctl = CTL_THEME_PLUS;
        if (ctl != ui->active_ctl) {
            ui->active_ctl = ctl;
            mark_display_card(ui, 4);
        }
        return;
    }
    case CTL_BAR_SLIDER:
        if (ui->screen == SCR_SETTINGS)
            set_bar_height_from_x(ui, x);
        return;
    case CTL_BAR_MINUS:
    case CTL_BAR_PLUS: {
        int ctl = CTL_NONE;
        if (rect_contains(&ui->bar_minus_rect, x, y))
            ctl = CTL_BAR_MINUS;
        else if (rect_contains(&ui->bar_plus_rect, x, y))
            ctl = CTL_BAR_PLUS;
        if (ctl != ui->active_ctl) {
            ui->active_ctl = ctl;
            mark_display_card(ui, 2);
        }
        return;
    }
    default:
        return;
    }
}

void ui_touch_up(struct Ui *ui, int x, int y)
{
    int ctl = ui->active_ctl, key = ui->active_key;

    (void)x;
    (void)y;
    ui->last_activity_ms = ui_now_ms();
    if (ui->screen_off) {
        if (!ui->double_tap_wake) {
            ui->wake_tap_armed = 0;
            ui->wake_touch_active = 0;
            return;
        }
        if (ui->wake_touch_active) {
            ui->wake_touch_active = 0;
            ui->wake_tap_armed = 1;
            ui->wake_tap_ms = ui_now_ms();
        }
        return;
    }
    if (ui->power_menu) {
        power_menu_commit(ui);
        return;
    }
    if (terminal_touch_up(ui, x, y))
        return;
    switch (ctl) {
    case CTL_LOCK:
        if (ui->screen == SCR_LOCK && ui->lock_drag) {
            if (ui->lock_progress >= 85) {
                ui->screen = SCR_HOME;
                ui_mark_all(ui);
            } else if (ui->lock_progress != 0) {
                mark_lock_slider(ui);
            }
            ui->lock_drag = 0;
            ui->lock_progress = 0;
        }
        break;
    case CTL_ICON:
        if (key == 0) {
            terminal_open(ui);
        } else if (key == 1) {
            ui->screen = SCR_SETTINGS;
            ui->settings_page = 0;
            wifi_refresh(ui, 0);
            ui_mark_all(ui);
        } else if (key == 2) {
            ui->calib_requested = 1;
        }
        break;
    case CTL_BACK:
        if (ui->wifi_hidden_mode) {
            wifi_hidden_clear(ui);
            break;
        }
        if (ui->wifi_pass_mode) {
            ui->wifi_pass_mode = 0;
            ui->kb_visible = 0;
            ui->wifi_password_len = 0;
            ui->wifi_password[0] = 0;
            ui->active_ctl = CTL_NONE;
            ui->active_key = -1;
            ui_mark_all(ui);
            break;
        }
        if (ui->screen == SCR_SETTINGS && ui->settings_page != 0) {
            if (ui->settings_page == 3)
                wifi_refresh(ui, 0);
            ui->settings_page = 0;
            ui_mark_all(ui);
        } else {
            ui->screen = SCR_HOME;
            ui->settings_page = 0;
            ui_mark_all(ui);
        }
        break;
    case CTL_SET_WIFI:
        if (ui->screen == SCR_SETTINGS) {
            ui->settings_page = 3;
            wifi_refresh(ui, 1);
            ui_mark_all(ui);
        }
        break;
    case CTL_WIFI_SWITCH:
        if (ui->screen == SCR_SETTINGS &&
            ((ui->settings_page == 0 &&
              rect_contains(&ui->wifi_switch_rect, x, y)) ||
             (ui->settings_page == 3 &&
              rect_contains(&ui->wifi_page_switch_rect, x, y))) &&
            ui->wifi_backend >= 0 &&
            wifi_backend_available(ui->wifi_backend)) {
            wifi_set_enabled(ui->wifi_backend, !ui->wifi_enabled);
            wifi_refresh(ui, ui->settings_page == 3);
            ui_mark_all(ui);
        }
        break;
    case CTL_WIFI_BACKEND:
        if (ui->screen == SCR_SETTINGS && ui->settings_page == 3 &&
            key >= 0 && key < WIFI_BACKEND_COUNT) {
            ui->wifi_backend = key;
            if (ui->persist)
                config_update_wifi_backend(key);
            wifi_refresh(ui, 1);
            ui_mark_all(ui);
        }
        break;
    case CTL_WIFI_SCAN:
        if (ui->screen == SCR_SETTINGS && ui->settings_page == 3) {
            wifi_refresh(ui, 1);
            ui_mark_all(ui);
        }
        break;
    case CTL_WIFI_HIDDEN:
        if (ui->screen == SCR_SETTINGS && ui->settings_page == 3)
            wifi_begin_hidden(ui);
        break;
    case CTL_WIFI_HIDDEN_SEC:
        if (ui->screen == SCR_SETTINGS && ui->wifi_hidden_mode &&
            key >= 0 && key < 2) {
            ui->wifi_hidden_secure = key;
            if (!ui->wifi_hidden_secure && ui->wifi_hidden_focus == 1)
                ui->wifi_hidden_focus = 0;
            ui_mark_all(ui);
        }
        break;
    case CTL_WIFI_HIDDEN_CONNECT:
        if (ui->screen == SCR_SETTINGS && ui->wifi_hidden_mode)
            wifi_hidden_connect(ui);
        break;
    case CTL_KEY:
        if (key >= 0) {
            if (ui->wifi_hidden_mode)
                wifi_hidden_key_pressed(ui, key);
            else if (ui->wifi_pass_mode)
                wifi_key_pressed(ui, key);
        }
        ui->active_ctl = CTL_NONE;
        ui->active_key = -1;
        ui_mark_all(ui);
        return;
    case CTL_WIFI_NET:
        if (ui->screen == SCR_SETTINGS && ui->settings_page == 3 &&
            key >= 0 && key < ui->wifi_count) {
            const struct WifiNetwork *net = &ui->wifi_networks[key];
            int saved = ui->wifi_backend >= 0 &&
                        wifi_network_saved(ui->wifi_backend, net->ssid);

            ui->wifi_selected_net = key;
            ui->wifi_password_len = 0;
            ui->wifi_password[0] = 0;
            if (net->secured && !saved)
                wifi_begin_password(ui, key);
            else
                wifi_connect_selected(ui);
            ui_mark_all(ui);
        }
        break;
    case CTL_WIFI_SCROLLBAR:
        ui->wifi_scroll_drag = 0;
        ui_mark_all(ui);
        break;
    case CTL_SET_DISPLAY:
        if (ui->screen == SCR_SETTINGS) {
            ui->settings_page = 1;
            ui_mark_all(ui);
        }
        break;
    case CTL_SET_LANGUAGE:
#if CONFIG_LANG_ZH_CN
        if (ui->screen == SCR_SETTINGS && ui->settings_page == 0) {
            lang_set(lang_get() == LANG_ZH_CN ? LANG_EN : LANG_ZH_CN);
            if (ui->persist)
                config_update_language(lang_get() == LANG_ZH_CN ? 1 : 0);
            ui_mark_all(ui);
        }
#endif
        break;
    case CTL_SET_SYSTEM:
        if (ui->screen == SCR_SETTINGS) {
            ui->settings_page = 2;
            ui_mark_all(ui);
        }
        break;
    case CTL_BR_MINUS:
        if (ui->sys.bright.available) {
            set_brightness_raw(ui, ui->sys.bright.raw - 1);
            mark_display_card(ui, 0);
            if (ui->persist)
                config_update_brightness(ui->sys.bright.raw);
        }
        break;
    case CTL_BR_PLUS:
        if (ui->sys.bright.available) {
            set_brightness_raw(ui, ui->sys.bright.raw + 1);
            mark_display_card(ui, 0);
            if (ui->persist)
                config_update_brightness(ui->sys.bright.raw);
        }
        break;
    case CTL_SLIDER:
        if (ui->screen == SCR_SETTINGS) {
            mark_display_card(ui, 0);
            if (ui->sys.bright.available && ui->persist)
                config_update_brightness(ui->sys.bright.raw);
        }
        break;
    case CTL_TIMEOUT:
        if (ui->screen == SCR_SETTINGS) {
            mark_display_card(ui, 1);
            if (ui->persist)
                config_update_timeout(ui->off_timeout);
        }
        break;
    case CTL_LOCKSWITCH:
        if (ui->screen == SCR_SETTINGS) {
            ui->lockscreen_enabled = !ui->lockscreen_enabled;
            if (ui->persist)
                config_update_lock_screen(ui->lockscreen_enabled);
            ui_mark_all(ui);
        }
        break;
    case CTL_DT2W_SWITCH:
        if (ui->screen == SCR_SETTINGS) {
            ui->double_tap_wake = !ui->double_tap_wake;
            ui->wake_tap_armed = 0;
            if (ui->persist)
                config_update_double_tap_wake(ui->double_tap_wake);
            ui_mark_all(ui);
        }
        break;
    case CTL_BATTERY:
        ui->power_menu = 1;
        ui_mark_all(ui);
        break;
    case CTL_BAR_MINUS:
        if (ui->screen == SCR_SETTINGS) {
            set_bar_height(ui, ui->bar_height - 1);
            if (ui->persist)
                config_update_bar_height(ui->bar_height);
            mark_display_card(ui, 2);
        }
        break;
    case CTL_BAR_PLUS:
        if (ui->screen == SCR_SETTINGS) {
            set_bar_height(ui, ui->bar_height + 1);
            if (ui->persist)
                config_update_bar_height(ui->bar_height);
            mark_display_card(ui, 2);
        }
        break;
    case CTL_BAR_SLIDER:
        if (ui->screen == SCR_SETTINGS) {
            if (ui->persist)
                config_update_bar_height(ui->bar_height);
            mark_display_card(ui, 2);
        }
        break;
    case CTL_MARGIN_L_MINUS:
        if (ui->screen == SCR_SETTINGS && ui->settings_page == 1) {
            set_status_margin_side(ui, 0, ui->status_margin_left - 1);
            if (ui->persist)
                config_update_status_margins(ui->status_margin_left,
                                             ui->status_margin_right);
            mark_display_card(ui, 3);
        }
        break;
    case CTL_MARGIN_L_PLUS:
        if (ui->screen == SCR_SETTINGS && ui->settings_page == 1) {
            set_status_margin_side(ui, 0, ui->status_margin_left + 1);
            if (ui->persist)
                config_update_status_margins(ui->status_margin_left,
                                             ui->status_margin_right);
            mark_display_card(ui, 3);
        }
        break;
    case CTL_MARGIN_R_MINUS:
        if (ui->screen == SCR_SETTINGS && ui->settings_page == 1) {
            set_status_margin_side(ui, 1, ui->status_margin_right - 1);
            if (ui->persist)
                config_update_status_margins(ui->status_margin_left,
                                             ui->status_margin_right);
            mark_display_card(ui, 3);
        }
        break;
    case CTL_MARGIN_R_PLUS:
        if (ui->screen == SCR_SETTINGS && ui->settings_page == 1) {
            set_status_margin_side(ui, 1, ui->status_margin_right + 1);
            if (ui->persist)
                config_update_status_margins(ui->status_margin_left,
                                             ui->status_margin_right);
            mark_display_card(ui, 3);
        }
        break;
    case CTL_MARGIN_SLIDER:
        if (ui->screen == SCR_SETTINGS && ui->settings_page == 1) {
            if (ui->persist)
                config_update_status_margins(ui->status_margin_left,
                                             ui->status_margin_right);
            mark_display_card(ui, 3);
        }
        break;
    case CTL_THEME_MINUS:
        if (ui->screen == SCR_SETTINGS && ui->settings_page == 1)
            theme_step(ui, -1);
        break;
    case CTL_THEME_PLUS:
        if (ui->screen == SCR_SETTINGS && ui->settings_page == 1)
            theme_step(ui, 1);
        break;
    default:
        break;
    }
    ui->active_ctl = CTL_NONE;
    ui->active_key = -1;
    ui->slider_drag = 0;
    ui->timeout_drag = 0;
    ui->term_scroll_drag = 0;
    ui->term_sb_drag = 0;
}
