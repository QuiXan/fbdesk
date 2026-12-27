#define _GNU_SOURCE
#include "ui.h"
#include "config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define KB_ROWS 6
#define KB_COLS 13
#define WAKE_DOUBLE_TAP_MS 500
#define SLIDER_TH_U 24
#define ACTIVE_TAB(ui) (&(ui)->tabs[(ui)->active_tab])

/* screen-off timeout stops in seconds; 0 means never */
static const int timeout_stops[] = { 30, 60, 180, 300, 600, 1800, 0 };
static const char *const timeout_labels[] = {
    "30s", "1m", "3m", "5m", "10m", "30m", "never"
};
#define TIMEOUT_STOPS 7
static int timeout_index(int sec);

enum {
    K_CHAR = 0,
    K_BACKSPACE,
    K_ENTER,
    K_SHIFT,
    K_CTRL,
    K_ALT,
    K_PAGE,                  /* toggle main <-> symbol page (Win position) */
    K_ESC,
    K_TAB,
    K_HOME,
    K_END,
    K_UP,
    K_DOWN,
    K_LEFT,
    K_RIGHT,
    K_F1, K_F2, K_F3, K_F4, K_F5, K_F6,
    K_F7, K_F8, K_F9, K_F10, K_F11, K_F12
};

/* Fixed top row: esc, tab, home, end and four arrows. */
static const struct KeyDef kb_nav[9] = {
    {"esc", K_ESC, 11}, {"tab", K_TAB, 11}, {"home", K_HOME, 13},
    {"end", K_END, 12}, {"left", K_LEFT, 13}, {"up", K_UP, 9},
    {"down", K_DOWN, 12}, {"right", K_RIGHT, 15}, {NULL, 0, 0}
};

/* Page 0: the normal letter/number keyboard (5 rows below kb_nav). */
static const struct KeyDef kb_alpha[5][KB_COLS] = {
    {
        {"1", K_CHAR, 10}, {"2", K_CHAR, 10}, {"3", K_CHAR, 10},
        {"4", K_CHAR, 10}, {"5", K_CHAR, 10}, {"6", K_CHAR, 10},
        {"7", K_CHAR, 10}, {"8", K_CHAR, 10}, {"9", K_CHAR, 10},
        {"0", K_CHAR, 10}, {NULL, 0, 0}
    },
    {
        {"q", K_CHAR, 10}, {"w", K_CHAR, 10}, {"e", K_CHAR, 10},
        {"r", K_CHAR, 10}, {"t", K_CHAR, 10}, {"y", K_CHAR, 10},
        {"u", K_CHAR, 10}, {"i", K_CHAR, 10}, {"o", K_CHAR, 10},
        {"p", K_CHAR, 10}, {NULL, 0, 0}
    },
    {
        {"a", K_CHAR, 10}, {"s", K_CHAR, 10}, {"d", K_CHAR, 10},
        {"f", K_CHAR, 10}, {"g", K_CHAR, 10}, {"h", K_CHAR, 10},
        {"j", K_CHAR, 10}, {"k", K_CHAR, 10}, {"l", K_CHAR, 10},
        {NULL, 0, 0}
    },
    {
        {"shift", K_SHIFT, 13}, {"z", K_CHAR, 9}, {"x", K_CHAR, 9},
        {"c", K_CHAR, 9}, {"v", K_CHAR, 9}, {"b", K_CHAR, 9},
        {"n", K_CHAR, 9}, {"m", K_CHAR, 9}, {"del", K_BACKSPACE, 15},
        {NULL, 0, 0}
    },
    {
        {"ctrl", K_CTRL, 12}, {"?123", K_PAGE, 12}, {"alt", K_ALT, 10},
        {" ", K_CHAR, 32}, {".", K_CHAR, 8}, {"/", K_CHAR, 8},
        {"enter", K_ENTER, 14}, {NULL, 0, 0}
    }
};

/* Page 1: function keys and extra symbols.  The second key on the bottom
 * row toggles back to the main page, in the same position as the main
 * page's second-page key (the "Win" key slot of a PC bottom row). */
static const struct KeyDef kb_symbols[5][KB_COLS] = {
    {
        {"f1", K_F1, 10}, {"f2", K_F2, 10}, {"f3", K_F3, 10},
        {"f4", K_F4, 10}, {"f5", K_F5, 10}, {"f6", K_F6, 10},
        {"f7", K_F7, 10}, {"f8", K_F8, 10}, {"f9", K_F9, 10},
        {"f10", K_F10, 14}, {"f11", K_F11, 14}, {"f12", K_F12, 14},
        {NULL, 0, 0}
    },
    {
        {"-", K_CHAR, 10}, {"_", K_CHAR, 10}, {"=", K_CHAR, 10},
        {"+", K_CHAR, 10}, {"/", K_CHAR, 10}, {"\\", K_CHAR, 10},
        {"|", K_CHAR, 10}, {"~", K_CHAR, 10}, {"`", K_CHAR, 10},
        {"\"", K_CHAR, 10}, {",", K_CHAR, 10}, {NULL, 0, 0}
    },
    {
        {"!", K_CHAR, 10}, {"@", K_CHAR, 10}, {"#", K_CHAR, 10},
        {"$", K_CHAR, 10}, {"%", K_CHAR, 10}, {"^", K_CHAR, 10},
        {"&", K_CHAR, 10}, {"*", K_CHAR, 10}, {"(", K_CHAR, 10},
        {")", K_CHAR, 10}, {NULL, 0, 0}
    },
    {
        {"[", K_CHAR, 10}, {"]", K_CHAR, 10}, {"{", K_CHAR, 10},
        {"}", K_CHAR, 10}, {"<", K_CHAR, 10}, {">", K_CHAR, 10},
        {";", K_CHAR, 10}, {":", K_CHAR, 10}, {"'", K_CHAR, 10},
        {"?", K_CHAR, 10}, {"del", K_BACKSPACE, 16}, {NULL, 0, 0}
    },
    {
        {"ctrl", K_CTRL, 12}, {"abc", K_PAGE, 12}, {" ", K_CHAR, 56},
        {"enter", K_ENTER, 15}, {NULL, 0, 0}
    }
};

static uint32_t col(struct Gfx *g, int r, int gc, int b)
{
    return gfx_rgb(g, (uint8_t)r, (uint8_t)gc, (uint8_t)b);
}

static int min_int(int a, int b)
{
    return a < b ? a : b;
}

static int max_int(int a, int b)
{
    return a > b ? a : b;
}

static void text_center(struct Gfx *g, int cx, int y, const char *s, int scale,
                        uint32_t color)
{
    gfx_text(g, cx - gfx_text_width(s, scale) / 2, y, s, scale, color);
}

/* Draw one (possibly long) line, wrapping at spaces or, for an overlong
 * single token, at characters.  Returns the next baseline y. */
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
            size_t k = pos + 1;
            while (k <= len && k - pos < sizeof(buf)) {
                memcpy(buf, s + pos, k - pos);
                buf[k - pos] = 0;
                if (gfx_text_width(buf, scale) > maxw)
                    break;
                k++;
            }
            best = k - 1;
            if (best <= pos)
                best = pos + 1;
            if (best > len)
                best = len;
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

static long long ui_now_ms(void)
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

    if (idx < 0 || idx > 3)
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

static void mark_term_scroll(struct Ui *ui)
{
    ui_mark_dirty(ui, 0, ui->status_h, ui->w,
                  ui->term_text_bottom - ui->status_h);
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

static void mark_term_cursor(struct Ui *ui)
{
    int cw, ch;

    if (ui->screen != SCR_TERM || !ACTIVE_TAB(ui)->started || ACTIVE_TAB(ui)->hist_view > 0 ||
        !ACTIVE_TAB(ui)->vt.cursor_visible)
        return;
    cw = 8 * ui->term_fs;
    ch = 16 * ui->term_fs;
    ui_mark_dirty(ui, ui->term_x + ACTIVE_TAB(ui)->vt.cx * cw,
                  ui->term_y + ACTIVE_TAB(ui)->vt.cy * ch, cw, ch);
}

static void cursor_reset(struct Ui *ui)
{
    ui->cursor_on = 1;
    ui->cursor_epoch_ms = ui_now_ms();
}

int ui_cursor_blink_active(const struct Ui *ui)
{
    return !ui->screen_off && !ui->power_menu && !ui->tab_close_confirm &&
           ui->screen == SCR_TERM && ACTIVE_TAB(ui)->started &&
           ACTIVE_TAB(ui)->vt.cursor_visible && ACTIVE_TAB(ui)->hist_view == 0;
}

static void cursor_blink_tick(struct Ui *ui)
{
    long long elapsed;
    int on;

    if (!ui_cursor_blink_active(ui))
        return;
    elapsed = ui_now_ms() - ui->cursor_epoch_ms;
    on = elapsed < 0 ? 1 : (((elapsed / 500) % 2) == 0);
    if (on != ui->cursor_on) {
        ui->cursor_on = on;
        mark_term_cursor(ui);
    }
}

static void calc_term_geom(struct Ui *ui)
{
    int u = ui->u;
    int fs = max_int(2, u - 1);
    int pad = 4 * u;
    int top = ui->status_h + ui->header_h + ui->tab_h + 2 * u;
    int bot = ui->kb_visible ? ui->h - KB_ROWS * ui->key_h : ui->h;
    int sb_w = max_int(8, 8 * u);
    int sb_gap = max_int(2, u);
    int cols, rows;

    cols = (ui->w - 2 * pad - sb_gap - sb_w) / (8 * fs);
    rows = (bot - top - pad) / (16 * fs);
    if (cols < 1)
        cols = 1;
    if (cols > VT_MAX_COLS)
        cols = VT_MAX_COLS;
    if (rows < 1)
        rows = 1;
    if (rows > VT_MAX_ROWS)
        rows = VT_MAX_ROWS;
    ui->term_fs = fs;
    ui->term_x = pad;
    ui->term_y = top;
    ui->term_cols = cols;
    ui->term_rows = rows;
    ui->term_text_top = ui->status_h + ui->header_h + ui->tab_h;
    ui->term_text_bottom = bot;
    ui->term_sb_x = ui->w - pad - sb_w;
    ui->term_sb_y = top;
    ui->term_sb_w = sb_w;
    ui->term_sb_h = rows * 16 * fs;
}

static void term_tab_start(struct Ui *ui, int idx)
{
    struct TermTab *t;
    char err[128];

    if (idx < 0 || idx >= TERM_MAX_TABS)
        return;
    t = &ui->tabs[idx];
    if (t->started)
        return;
    vt_init(&t->vt, ui->term_cols, ui->term_rows);
    t->started = 1;
    t->exit_shown = 0;
    t->error_shown = 0;
    t->hist_view = 0;
    if (shell_start(&t->sh, ui->term_cols, ui->term_rows, err, sizeof(err)) != 0) {
        char buf[512];
        snprintf(t->error, sizeof(t->error), "%s", err);
        snprintf(buf, sizeof(buf), "\r\n%s\r\n", t->error);
        vt_feed(&t->vt, (const unsigned char *)buf, strlen(buf));
        t->error_shown = 1;
    }
}

static void term_message(struct Ui *ui, const char *text)
{
    char buf[512];
    int n;
    struct TermTab *t = ACTIVE_TAB(ui);

    if (!t->started || !t->vt.grid)
        return;
    n = snprintf(buf, sizeof(buf), "\r\n%s\r\n", text);
    if (n > 0)
        vt_feed(&t->vt, (const unsigned char *)buf,
                (size_t)min_int(n, (int)sizeof(buf) - 1));
}

static void term_ensure(struct Ui *ui)
{
    calc_term_geom(ui);
    if (ui->tab_count <= 0) {
        memset(&ui->tabs[0], 0, sizeof(ui->tabs[0]));
        ui->tabs[0].sh.fd = -1;
        ui->active_tab = 0;
        ui->tab_count = 1;
    }
    if (ui->active_tab < 0 || ui->active_tab >= ui->tab_count)
        ui->active_tab = ui->tab_count - 1;
    term_tab_start(ui, ui->active_tab);
}

static void term_sync(struct Ui *ui, int reset_view)
{
    int cleared = 0;
    struct TermTab *t = ACTIVE_TAB(ui);

    calc_term_geom(ui);
    if (!t->started || !t->vt.grid)
        return;
    if (t->vt.cols != ui->term_cols || t->vt.rows != ui->term_rows) {
        cleared = vt_resize(&t->vt, ui->term_cols, ui->term_rows);
        shell_resize(&t->sh, ui->term_cols, ui->term_rows);
    }
    if (reset_view || cleared)
        t->hist_view = 0;
    if (t->hist_view > t->vt.hist_count)
        t->hist_view = t->vt.hist_count;
}

static void term_restart(struct Ui *ui)
{
    struct TermTab *t = ACTIVE_TAB(ui);
    char err[128];

    if (!t->started) {
        term_ensure(ui);
        return;
    }
    shell_stop(&t->sh);
    term_sync(ui, 1);
    if (shell_start(&t->sh, ui->term_cols, ui->term_rows, err, sizeof(err)) == 0) {
        t->exit_shown = 0;
        t->error_shown = 0;
    } else {
        snprintf(t->error, sizeof(t->error), "%s", err);
        term_message(ui, t->error);
        t->exit_shown = 1;
    }
    t->hist_view = 0;
}

static void term_reset_drag(struct Ui *ui)
{
    ui->active_ctl = CTL_NONE;
    ui->active_key = -1;
    ui->term_scroll_drag = 0;
    ui->term_sb_drag = 0;
    ui->term_sb_grab = 0;
}

static void term_activate_tab(struct Ui *ui, int idx)
{
    if (idx < 0 || idx >= ui->tab_count || idx == ui->active_tab)
        return;
    ui->active_tab = idx;
    term_reset_drag(ui);
    calc_term_geom(ui);
    term_sync(ui, 0);
    cursor_reset(ui);
    ui_mark_all(ui);
}

static int term_add_tab(struct Ui *ui)
{
    int idx;

    calc_term_geom(ui);
    if (ui->tab_count >= TERM_MAX_TABS)
        return -1;
    idx = ui->tab_count;
    memset(&ui->tabs[idx], 0, sizeof(ui->tabs[idx]));
    ui->tabs[idx].sh.fd = -1;
    ui->tab_count++;
    ui->active_tab = idx;
    term_tab_start(ui, idx);
    term_reset_drag(ui);
    cursor_reset(ui);
    ui_mark_all(ui);
    return idx;
}

static void term_close_tab(struct Ui *ui, int idx)
{
    struct TermTab *t;
    int i;

    if (idx < 0 || idx >= ui->tab_count)
        return;
    t = &ui->tabs[idx];
    if (t->started) {
        shell_stop(&t->sh);
        vt_free(&t->vt);
    }
    for (i = idx; i + 1 < ui->tab_count; i++)
        ui->tabs[i] = ui->tabs[i + 1];
    memset(&ui->tabs[ui->tab_count - 1], 0,
           sizeof(ui->tabs[ui->tab_count - 1]));
    ui->tabs[ui->tab_count - 1].sh.fd = -1;
    ui->tab_count--;
    ui->tab_close_confirm = 0;
    ui->tab_close_index = -1;
    term_reset_drag(ui);
    if (ui->tab_count <= 0) {
        ui->tab_count = 0;
        ui->active_tab = 0;
        ui->screen = SCR_HOME;
        ui_mark_all(ui);
        return;
    }
    if (ui->active_tab > idx)
        ui->active_tab--;
    else if (ui->active_tab >= ui->tab_count)
        ui->active_tab = ui->tab_count - 1;
    calc_term_geom(ui);
    term_sync(ui, 0);
    cursor_reset(ui);
    ui_mark_all(ui);
}

static int term_tab_busy(struct Ui *ui, int idx)
{
    if (idx < 0 || idx >= ui->tab_count)
        return 0;
    return ui->tabs[idx].started && shell_busy(&ui->tabs[idx].sh);
}

int ui_term_fd_at(const struct Ui *ui, int idx)
{
    if (idx < 0 || idx >= ui->tab_count)
        return -1;
    if (!ui->tabs[idx].started || !ui->tabs[idx].sh.running ||
        ui->tabs[idx].sh.fd < 0)
        return -1;
    return ui->tabs[idx].sh.fd;
}

int ui_term_pump_at(struct Ui *ui, int idx)
{
    char buf[4096];
    int any = 0, i;
    struct TermTab *t;

    if (idx < 0 || idx >= ui->tab_count)
        return 0;
    t = &ui->tabs[idx];
    if (!t->started || !t->sh.running)
        return 0;
    for (i = 0; i < 16; i++) {
        int r = shell_read(&t->sh, buf, sizeof(buf));
        if (r > 0) {
            vt_feed(&t->vt, (const unsigned char *)buf, (size_t)r);
            any = 1;
            continue;
        }
        if (r == 0)
            break;
        shell_stop(&t->sh);
        if (!t->exit_shown) {
            vt_feed(&t->vt,
                    (const unsigned char *)"\r\n[shell exited - press Enter to restart]\r\n",
                    strlen("\r\n[shell exited - press Enter to restart]\r\n"));
            t->exit_shown = 1;
            any = 1;
        }
        break;
    }
    if (any) {
        if (t->hist_view > t->vt.hist_count)
            t->hist_view = t->vt.hist_count;
        if (idx == ui->active_tab) {
            cursor_reset(ui);
            if (ui->screen == SCR_TERM)
                ui_mark_dirty(ui, 0, ui->term_text_top, ui->w,
                              ui->term_text_bottom - ui->term_text_top);
        }
    }
    return any;
}

int ui_term_fd(const struct Ui *ui)
{
    return ui_term_fd_at(ui, ui->active_tab);
}

int ui_term_pump(struct Ui *ui)
{
    int i, any = 0;

    for (i = 0; i < ui->tab_count; i++)
        any |= ui_term_pump_at(ui, i);
    return any;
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
    ui->bar_height = BAR_HEIGHT_DEFAULT;
    ui->status_h = ui->header_h = ui->tab_h =
        max_int(30, h * BAR_HEIGHT_DEFAULT / 100);
    ui->key_h = min_int(46 * ui->u, max_int(20, h * 36 / 100 / KB_ROWS));
    ui->screen = SCR_LOCK;
    ui->active_key = -1;
    ui->tab_close_index = -1;
    ui->term_fs = max_int(2, ui->u - 1);
    ui->term_cols = 0;
    ui->term_rows = 0;
    for (int i = 0; i < TERM_MAX_TABS; i++) {
        ui->tabs[i].sh.fd = -1;
        ui->tabs[i].sh.pid = 0;
    }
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
    ui->off_timeout = 60;
    ui->lockscreen_enabled = 1;
    ui->dimmed = 0;
    ui->saved_brightness = 0;
    ui->wake_tap_armed = 0;
    ui->wake_touch_active = 0;
    ui->wake_start_x = ui->wake_start_y = 0;
    ui->wake_tap_ms = 0;
    cursor_reset(ui);
    calc_term_geom(ui);
    ui_mark_all(ui);
}

void ui_free(struct Ui *ui)
{
    int i;

    for (i = 0; i < ui->tab_count; i++) {
        if (ui->tabs[i].started) {
            shell_stop(&ui->tabs[i].sh);
            vt_free(&ui->tabs[i].vt);
            ui->tabs[i].started = 0;
        }
    }
    ui->tab_count = 0;
}

static void term_resize_all(struct Ui *ui)
{
    int i, active = ui->active_tab;

    for (i = 0; i < ui->tab_count; i++) {
        ui->active_tab = i;
        calc_term_geom(ui);
        term_sync(ui, 0);
    }
    ui->active_tab = active;
    calc_term_geom(ui);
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
    ui->off_timeout = timeout;
    if (bright.available)
        ui->sys.bright = bright;
    ui->screen = SCR_HOME;
    term_resize_all(ui);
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
    ui->power_menu = 0;
    ui->wake_tap_armed = 0;
    ui->wake_touch_active = 0;
    ui_clear_dirty(ui);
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
    cursor_blink_tick(ui);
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
    uint32_t fg = col(g, 220, 228, 236);
    uint32_t bg = col(g, 10, 15, 22);
    uint32_t fill;

    gfx_fill(g, x, y, bw, bh, fg);
    gfx_fill(g, x + border, y + border, bw - 2 * border, bh - 2 * border, bg);
    gfx_fill(g, x + bw, y + bh / 4, nub, bh / 2, fg);
    if (level < 0)
        return;
    if (charging)
        fill = col(g, 70, 205, 150);
    else if (level <= 15)
        fill = col(g, 235, 90, 95);
    else if (level <= 35)
        fill = col(g, 235, 190, 90);
    else
        fill = col(g, 90, 210, 145);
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

/* Shared flat slider: rounded track, blue fill and a rounded-square handle
 * whose side equals the track thickness. */
static void draw_flat_slider(struct Gfx *g, int x, int y, int w, int th,
                             int fillw, int knob_x, int u, uint32_t handle)
{
    int rad = max_int(4, u * 2);

    gfx_round_rect(g, x, y, w, th, rad, col(g, 31, 45, 61));
    if (fillw > 0)
        gfx_round_rect(g, x, y, fillw, th, rad, col(g, 56, 124, 235));
    gfx_round_rect(g, knob_x, y, th, th, rad, handle);
}

static void draw_status(struct Ui *ui, struct Gfx *g)
{
    int u = ui->u;
    int ts = max_int(1, u);
    int th = 16 * ts, ty = (ui->status_h - th) / 2;
    uint32_t bg = col(g, 10, 15, 22);
    uint32_t fg = col(g, 220, 228, 236);
    int icon_x, icon_y, text_w, btxt_x;
    int time_x, time_w, ip_ts, ip_w, free_x0, free_x1;
    int margin_l = ui->w * ui->status_margin_left / 100;
    int margin_r = ui->w * ui->status_margin_right / 100;
    const char *ips;
    char btxt[32];
    int level = -1, charging = 0;

    gfx_fill(g, 0, 0, ui->w, ui->status_h, bg);
    gfx_fill(g, 0, ui->status_h - max_int(1, u / 2), ui->w,
             max_int(1, u / 2), col(g, 30, 43, 58));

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
        snprintf(btxt, sizeof(btxt), "AC");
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

    ips = ui->sys.has_ip ? ui->sys.ip : "no ip";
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
                 ui->sys.has_ip ? col(g, 95, 210, 150) :
                                  col(g, 150, 128, 128));
    }
}

static void draw_header(struct Ui *ui, struct Gfx *g, const char *title,
                        int kb_toggle)
{
    int u = ui->u, y0 = ui->status_h, h = ui->header_h;
    int fs = max_int(1, u);
    uint32_t fg = col(g, 225, 233, 241);
    uint32_t accent = col(g, 110, 175, 255);
    const char *back = "< back";
    int tw = gfx_text_width(back, fs);

    gfx_fill(g, 0, y0, ui->w, h, col(g, 16, 23, 32));
    gfx_fill(g, 0, y0 + h - 1, ui->w, 1, col(g, 34, 47, 62));

    ui->back_rect.x = 10 * u;
    ui->back_rect.y = y0 + 5 * u;
    ui->back_rect.w = tw + 16 * u;
    ui->back_rect.h = h - 10 * u;
    gfx_text(g, ui->back_rect.x + 8 * u, y0 + (h - 16 * fs) / 2, back, fs,
             ui->active_ctl == CTL_BACK ? accent : fg);

    text_center(g, ui->w / 2, y0 + (h - 16 * u) / 2, title, u, fg);

    ui->kb_toggle_rect.w = 0;
    ui->kb_toggle_rect.h = 0;
    if (kb_toggle) {
        const char *s = ui->kb_visible ? "hide" : "kb";
        tw = gfx_text_width(s, fs);
        ui->kb_toggle_rect.x = ui->w - 10 * u - (tw + 16 * u);
        ui->kb_toggle_rect.y = y0 + 5 * u;
        ui->kb_toggle_rect.w = tw + 16 * u;
        ui->kb_toggle_rect.h = h - 10 * u;
        gfx_text(g, ui->kb_toggle_rect.x + 8 * u, y0 + (h - 16 * fs) / 2, s,
                 fs, ui->active_ctl == CTL_KBTOGGLE ? accent : fg);
    }
}

static const struct KeyDef *kb_row(const struct Ui *ui, int r)
{
    const struct KeyDef (*rows)[KB_COLS];

    if (r == 0)
        return kb_nav;
    rows = ui->kb_page == 0 ? kb_alpha : kb_symbols;
    return rows[r - 1];
}

static void keyboard_layout(struct Ui *ui)
{
    int margin = 4 * ui->u;
    int gap = max_int(2, ui->key_h / 12);
    int top = ui->h - KB_ROWS * ui->key_h;
    int usable = ui->w - 2 * margin;
    int r, c;

    ui->key_count = 0;
    for (r = 0; r < KB_ROWS; r++) {
        const struct KeyDef *row = kb_row(ui, r);
        int sum = 0;
        double unit, xpos;
        for (c = 0; c < KB_COLS && row[c].label; c++)
            sum += row[c].weight;
        if (sum <= 0)
            continue;
        unit = (double)usable * 10.0 / (double)sum;
        xpos = margin + (usable - sum * unit / 10.0) / 2.0;
        for (c = 0; c < KB_COLS && row[c].label; c++) {
            double wk = row[c].weight * unit / 10.0;
            if (ui->key_count < (int)(sizeof(ui->key_rects) / sizeof(ui->key_rects[0]))) {
                struct KeyRect *kr = &ui->key_rects[ui->key_count++];
                kr->def = &row[c];
                kr->r.x = (int)(xpos + 0.5) + gap / 2;
                kr->r.y = top + r * ui->key_h + gap / 2;
                kr->r.w = (int)(wk - gap);
                kr->r.h = ui->key_h - gap;
            }
            xpos += wk;
        }
    }
}

static void draw_keyboard(struct Ui *ui, struct Gfx *g)
{
    int top = ui->h - KB_ROWS * ui->key_h;
    int fs = max_int(1, ui->u);
    uint32_t bg = col(g, 11, 15, 21);
    uint32_t normal = col(g, 43, 55, 69);
    uint32_t special = col(g, 28, 38, 50);
    uint32_t accent = col(g, 56, 124, 235);
    uint32_t fg = col(g, 238, 243, 248);
    uint32_t fg_special = col(g, 184, 199, 216);
    int i;

    gfx_fill(g, 0, top, ui->w, KB_ROWS * ui->key_h, bg);
    for (i = 0; i < ui->key_count; i++) {
        struct KeyRect *kr = &ui->key_rects[i];
        const struct KeyDef *d = kr->def;
        int is_special = d->code != K_CHAR || strlen(d->label) > 1;
        int lit = (ui->active_ctl == CTL_KEY && i == ui->active_key) ||
                  (d->code == K_SHIFT && ui->shift) ||
                  (d->code == K_CTRL && ui->ctrl) ||
                  (d->code == K_ALT && ui->alt);
        uint32_t kc = lit ? accent : (is_special ? special : normal);
        uint32_t tc = lit ? fg : (is_special ? fg_special : fg);
        int tw, tx, ty, use_fs = fs;

        gfx_round_rect(g, kr->r.x, kr->r.y, kr->r.w, kr->r.h,
                       max_int(3, ui->key_h / 12), kc);
        if (d->label[0] == ' ' || !d->label[0])
            continue;
        while (use_fs > 1 && gfx_text_width(d->label, use_fs) > kr->r.w - 6 * ui->u)
            use_fs--;
        tw = gfx_text_width(d->label, use_fs);
        tx = kr->r.x + (kr->r.w - tw) / 2;
        ty = kr->r.y + (kr->r.h - 16 * use_fs) / 2;
        gfx_text(g, tx, ty, d->label, use_fs, tc);
    }
}

static void render_lock(struct Ui *ui, struct Gfx *g)
{
    int u = ui->u, w = ui->w, h = ui->h;
    int cs = lock_clock_scale(ui);
    int time_h, time_w, time_y;
    int track_x, track_w, track_h, track_y, travel, knob_x, fillw, hint_y;
    int i, y0, y1;
    uint32_t dim = col(g, 176, 192, 208);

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
             col(g, 235, 242, 248));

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
    text_center(g, w / 2, hint_y, "Slide right to unlock", u, dim);

    fillw = knob_x + track_h - track_x;
    draw_flat_slider(g, track_x, track_y, track_w, track_h, fillw, knob_x,
                     u, col(g, 238, 243, 248));
}

static void render_home(struct Ui *ui, struct Gfx *g)
{
    int u = ui->u;
    static const char *const names[] = { "term", "setting", "calib" };
    int size = 76 * u, gap = 40 * u;
    int x0 = (ui->w - (3 * size + 2 * gap)) / 2;
    int y0 = ui->status_h + (ui->h - ui->status_h) / 4;
    int i, gy0, gy1;
    int rad = 16 * u;
    uint32_t label = col(g, 226, 234, 242);
    uint32_t border = col(g, 238, 243, 248);
    uint32_t colors[] = { col(g, 48, 160, 112), col(g, 66, 122, 208),
                          col(g, 208, 138, 60) };

    gy0 = max_int(ui->status_h, g->clip_y);
    gy1 = min_int(ui->h, g->clip_y + g->clip_h);
    for (i = gy0; i < gy1; i++) {
        int t = (i - ui->status_h) * 256 / max_int(1, ui->h - ui->status_h);
        int r = 23 - 12 * t / 256;
        int gg = 34 - 20 * t / 256;
        int b = 50 - 30 * t / 256;
        gfx_fill(g, 0, i, ui->w, 1, col(g, r, gg, b));
    }

    for (i = 0; i < 3; i++) {
        int x = x0 + i * (size + gap);
        int active = ui->active_ctl == CTL_ICON && ui->active_key == i;
        ui->icon_rect[i].x = x;
        ui->icon_rect[i].y = y0;
        ui->icon_rect[i].w = size;
        ui->icon_rect[i].h = size + 12 * u + 16 * u;
        if (active) {
            int b = 3 * u;
            gfx_round_rect(g, x - b, y0 - b, size + 2 * b, size + 2 * b,
                           rad + b, border);
        }
        gfx_round_rect(g, x, y0, size, size, rad, colors[i]);
        text_center(g, x + size / 2, y0 + size + 12 * u, names[i], u,
                    active ? border : label);
    }
}

static int term_sb_thumb_h(const struct Ui *ui)
{
    int hist = ACTIVE_TAB(ui)->vt.hist_count, rows = ACTIVE_TAB(ui)->vt.rows;
    int total, th;

    if (hist <= 0 || rows <= 0)
        return 0;
    total = hist + rows;
    th = ui->term_sb_h * rows / total;
    if (th < max_int(32, 6 * ui->u))
        th = max_int(32, 6 * ui->u);
    if (th > ui->term_sb_h)
        th = ui->term_sb_h;
    return th;
}

static int term_sb_thumb_y(const struct Ui *ui, int th)
{
    int hist = ACTIVE_TAB(ui)->vt.hist_count;
    int h = ui->term_sb_h;

    if (hist <= 0 || th <= 0)
        return ui->term_sb_y;
    if (ACTIVE_TAB(ui)->hist_view >= hist)
        return ui->term_sb_y;
    return ui->term_sb_y + (h - th) * (hist - ACTIVE_TAB(ui)->hist_view) / hist;
}

static void term_sb_scroll_to(struct Ui *ui, int thumb_y)
{
    int hist = ACTIVE_TAB(ui)->vt.hist_count;
    int th = term_sb_thumb_h(ui);
    int h = ui->term_sb_h;
    int span, view;

    if (hist <= 0 || th <= 0 || h <= th)
        return;
    span = h - th;
    if (thumb_y < ui->term_sb_y)
        thumb_y = ui->term_sb_y;
    if (thumb_y > ui->term_sb_y + span)
        thumb_y = ui->term_sb_y + span;
    view = hist - (thumb_y - ui->term_sb_y) * hist / span;
    if (view < 0)
        view = 0;
    if (view > hist)
        view = hist;
    if (view != ACTIVE_TAB(ui)->hist_view) {
        ACTIVE_TAB(ui)->hist_view = view;
        cursor_reset(ui);
        mark_term_scroll(ui);
    }
}

static void draw_term_scrollbar(struct Ui *ui, struct Gfx *g)
{
    int x = ui->term_sb_x, y = ui->term_sb_y;
    int w = ui->term_sb_w, h = ui->term_sb_h;
    int rad, th;
    uint32_t track = col(g, 31, 45, 61);
    uint32_t thumb = col(g, 92, 152, 230);

    if (w <= 0 || h <= 0)
        return;
    if (ACTIVE_TAB(ui)->hist_view <= 0 && !ui->term_sb_drag)
        return;
    rad = w / 2;
    gfx_round_rect(g, x, y, w, h, rad, track);
    th = term_sb_thumb_h(ui);
    if (th > 0)
        gfx_round_rect(g, x, term_sb_thumb_y(ui, th), w, th, rad, thumb);
}

static void render_tab_bar(struct Ui *ui, struct Gfx *g)
{
    int u = ui->u;
    int y = ui->status_h + ui->header_h;
    int h = ui->tab_h;
    int pad = max_int(4, 2 * u);
    int add_h, add_w;
    int count = ui->tab_count;
    int avail = 0;
    int tab_w = 0, close_w, tab_fs, desired;
    int leftpad = 7 * u, gap = max_int(1, u), rightpad = 2 * u;
    int tab_y, tab_h2, x, i;
    uint32_t bar_bg = col(g, 20, 28, 38);

    tab_y = y + 2 * u;
    tab_h2 = h - 4 * u;
    add_h = tab_h2;
    add_w = add_h;

    ui->tab_bar_rect.x = 0;
    ui->tab_bar_rect.y = y;
    ui->tab_bar_rect.w = ui->w;
    ui->tab_bar_rect.h = h;
    gfx_fill(g, 0, y, ui->w, h, bar_bg);
    gfx_fill(g, 0, y + h - max_int(1, u / 2), ui->w, max_int(1, u / 2),
             col(g, 34, 47, 62));
    if (count > 0)
        avail = ui->w - 2 * pad - add_w - 2 * u;
    if (avail < count)
        avail = count;
    close_w = max_int(32, 16 * u);
    tab_fs = max_int(1, u - 1);
    desired = leftpad + gfx_text_width("term 5", tab_fs) + gap +
              close_w + rightpad;
    while (tab_fs > 1 && count * desired > avail) {
        tab_fs--;
        desired = leftpad + gfx_text_width("term 5", tab_fs) + gap +
                  close_w + rightpad;
    }
    if (count > 0) {
        tab_w = count * desired <= avail ? desired : avail / count;
        if (tab_w < 1)
            tab_w = 1;
    }

    x = pad;
    for (i = 0; i < count; i++) {
        int active = i == ui->active_tab;
        int selected = ui->active_ctl == CTL_TAB && ui->active_key == i;
        int close_sel = ui->active_ctl == CTL_TAB_CLOSE && ui->active_key == i;
        uint32_t bg = selected ? col(g, 56, 124, 235) :
                      active ? col(g, 40, 53, 68) : col(g, 27, 36, 47);
        uint32_t fg = (active || selected) ? col(g, 238, 243, 248) :
                                            col(g, 160, 174, 189);
        char label[24];
        int label_x = x + leftpad;
        int close_x = x + tab_w - rightpad - close_w;

        ui->tab_rect[i].x = x;
        ui->tab_rect[i].y = tab_y;
        ui->tab_rect[i].w = tab_w;
        ui->tab_rect[i].h = tab_h2;
        ui->tab_close_rect[i].x = close_x;
        ui->tab_close_rect[i].y = tab_y;
        ui->tab_close_rect[i].w = close_w;
        ui->tab_close_rect[i].h = tab_h2;
        gfx_round_rect(g, x + u, tab_y, tab_w - 2 * u, tab_h2,
                       max_int(4, 5 * u), bg);
        if (close_sel) {
            int hs = min_int(close_w, tab_h2 - 4 * u);
            gfx_round_rect(g, close_x, tab_y + (tab_h2 - hs) / 2, close_w,
                           hs, max_int(4, 5 * u), col(g, 56, 124, 235));
        }
        snprintf(label, sizeof(label), "term %d", i + 1);
        gfx_text(g, label_x, tab_y + (tab_h2 - 16 * tab_fs) / 2,
                 label, tab_fs, fg);
        text_center(g, close_x + close_w / 2,
                    tab_y + (tab_h2 - 16 * tab_fs) / 2, "x", tab_fs,
                    close_sel ? col(g, 255, 255, 255) : fg);
        x += tab_w;
    }
    ui->tab_add_rect.x = ui->w - pad - add_w;
    ui->tab_add_rect.y = tab_y;
    ui->tab_add_rect.w = add_w;
    ui->tab_add_rect.h = add_h;
    {
        int disabled = count >= TERM_MAX_TABS;
        int selected = ui->active_ctl == CTL_TAB_ADD;
        uint32_t bg = disabled ? col(g, 34, 42, 53) :
                      selected ? col(g, 72, 146, 250) : col(g, 40, 53, 68);
        int fs = add_h / 16;
        if (fs < 1)
            fs = 1;
        if (fs > u + 2)
            fs = u + 2;
        gfx_round_rect(g, ui->tab_add_rect.x, ui->tab_add_rect.y, add_w,
                       add_h, max_int(4, 8 * u), bg);
        text_center(g, ui->tab_add_rect.x + add_w / 2,
                    ui->tab_add_rect.y + (add_h - 16 * fs) / 2, "+", fs,
                    disabled ? col(g, 110, 122, 136) :
                               col(g, 235, 241, 248));
    }
}

static void tab_hit(struct Ui *ui, int x, int y, int *ctl, int *key)
{
    int i;

    *ctl = CTL_NONE;
    *key = -1;
    if (!rect_contains(&ui->tab_bar_rect, x, y))
        return;
    for (i = 0; i < ui->tab_count; i++) {
        if (rect_contains(&ui->tab_close_rect[i], x, y)) {
            *ctl = CTL_TAB_CLOSE;
            *key = i;
            return;
        }
    }
    if (rect_contains(&ui->tab_add_rect, x, y)) {
        *ctl = CTL_TAB_ADD;
        return;
    }
    for (i = 0; i < ui->tab_count; i++) {
        if (rect_contains(&ui->tab_rect[i], x, y)) {
            *ctl = CTL_TAB;
            *key = i;
            return;
        }
    }
}

static void render_term(struct Ui *ui, struct Gfx *g)
{
    int u = ui->u;
    char title[32];

    gfx_fill(g, 0, ui->status_h, ui->w, ui->h - ui->status_h,
             col(g, 16, 20, 24));
    if (!ACTIVE_TAB(ui)->started)
        term_ensure(ui);
    term_sync(ui, 0);
    if (gfx_intersects(g, 0, ui->status_h, ui->w, ui->header_h)) {
        if (ACTIVE_TAB(ui)->hist_view > 0)
            snprintf(title, sizeof(title), "term -%d", ACTIVE_TAB(ui)->hist_view);
        else
            snprintf(title, sizeof(title), "term");
        draw_header(ui, g, title, 1);
    }
    render_tab_bar(ui, g);
    if (gfx_intersects(g, 0, ui->term_text_top, ui->w,
                       ui->term_text_bottom - ui->term_text_top)) {
        vt_render(&ACTIVE_TAB(ui)->vt, g, ui->term_x, ui->term_y, ui->term_fs,
                  ACTIVE_TAB(ui)->hist_view, ui->cursor_on);
        draw_term_scrollbar(ui, g);
    }
    if (ui->kb_visible) {
        int kb_y = ui->h - KB_ROWS * ui->key_h;
        if (gfx_intersects(g, 0, kb_y, ui->w, KB_ROWS * ui->key_h)) {
            keyboard_layout(ui);
            draw_keyboard(ui, g);
        }
    } else {
        ui->key_count = 0;
    }
    (void)u;
}

static void draw_button(struct Ui *ui, struct Gfx *g, const struct Rect *r,
                        const char *label, int lit)
{
    uint32_t bg = lit ? col(g, 56, 124, 235) : col(g, 40, 53, 68);
    uint32_t fg = col(g, 235, 241, 248);
    int u = ui->u;
    int fs = u;
    int tw = gfx_text_width(label, fs);

    gfx_round_rect(g, r->x, r->y, r->w, r->h, 8 * u, bg);
    gfx_text(g, r->x + (r->w - tw) / 2, r->y + (r->h - 16 * fs) / 2,
             label, fs, fg);
}

static void draw_settings_card(struct Ui *ui, struct Gfx *g,
                               const struct Rect *r, int active)
{
    int rad = max_int(8, 8 * ui->u);
    int bw = max_int(2, ui->u);
    uint32_t border = active ? col(g, 56, 124, 235) : col(g, 48, 63, 82);
    uint32_t bg = col(g, 24, 33, 45);

    gfx_round_rect(g, r->x, r->y, r->w, r->h, rad, border);
    gfx_round_rect(g, r->x + bw, r->y + bw, r->w - 2 * bw,
                   r->h - 2 * bw, max_int(4, rad - bw), bg);
}

static void draw_switch(struct Ui *ui, struct Gfx *g, int sx, int sy,
                        int sw, int sh, int on)
{
    int knob = 16 * ui->u;
    int rad = max_int(4, 2 * ui->u);
    int kx;

    if (on) {
        gfx_round_rect(g, sx, sy, sw, sh, rad, col(g, 56, 124, 235));
        kx = sx + sw - knob - 2 * ui->u;
    } else {
        gfx_round_rect(g, sx, sy, sw, sh, rad, col(g, 45, 59, 76));
        kx = sx + 2 * ui->u;
    }
    gfx_round_rect(g, kx, sy + 2 * ui->u, knob, knob, rad,
                   on ? col(g, 238, 243, 248) : col(g, 160, 170, 180));
}

static void draw_settings_row_value(struct Ui *ui, struct Gfx *g,
                                   const struct Rect *card, int fs,
                                   const char *text, int chevron)
{
    int u = ui->u;
    int right = card->x + card->w - 10 * u;
    int w = gfx_text_width(text, fs);
    int ty = card->y + (card->h - 16 * fs) / 2;
    uint32_t dim = col(g, 170, 183, 197);

    if (chevron) {
        int cw = gfx_text_width(">", u);
        int cx = right - cw;
        gfx_text(g, cx, card->y + (card->h - 16 * u) / 2, ">", u,
                 col(g, 110, 175, 255));
        right = cx - 8 * u;
    }
    if (w + 8 * u < right - (card->x + 10 * u))
        gfx_text(g, right - w, ty, text, fs, dim);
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
    uint32_t fg = col(g, 226, 234, 242);

    ui->set_root_display.x = x0;
    ui->set_root_display.y = y;
    ui->set_root_display.w = w;
    ui->set_root_display.h = card_h;
    y += card_h + gap;
    ui->set_root_lock.x = x0;
    ui->set_root_lock.y = y;
    ui->set_root_lock.w = w;
    ui->set_root_lock.h = card_h;
    y += card_h + gap;
    ui->set_root_system.x = x0;
    ui->set_root_system.y = y;
    ui->set_root_system.w = w;
    ui->set_root_system.h = card_h;

    draw_settings_card(ui, g, &ui->set_root_display,
                       ui->active_ctl == CTL_SET_DISPLAY);
    gfx_text(g, ui->set_root_display.x + 10 * u,
             ui->set_root_display.y + (card_h - 16 * u) / 2,
             "display", u, fg);
    if (ui->sys.bright.available)
        snprintf(btxt, sizeof(btxt), "%d/%d",
                 ui->sys.bright.raw, ui->sys.bright.max);
    else
        snprintf(btxt, sizeof(btxt), "n/a");
    snprintf(val, sizeof(val), "%s  %s", btxt,
             timeout_labels[timeout_index(ui->off_timeout)]);
    draw_settings_row_value(ui, g, &ui->set_root_display, fs, val, 1);

    draw_settings_card(ui, g, &ui->set_root_lock,
                       ui->active_ctl == CTL_LOCKSWITCH);
    gfx_text(g, ui->set_root_lock.x + 10 * u,
             ui->set_root_lock.y + (card_h - 16 * u) / 2,
             "lock screen", u, fg);
    {
        int sw = 42 * u, sh = 20 * u;
        int sx = ui->set_root_lock.x + ui->set_root_lock.w - 10 * u - sw;
        int sy = ui->set_root_lock.y + (card_h - sh) / 2;
        ui->lock_switch_rect.x = sx;
        ui->lock_switch_rect.y = sy;
        ui->lock_switch_rect.w = sw;
        ui->lock_switch_rect.h = sh;
        draw_switch(ui, g, sx, sy, sw, sh, ui->lockscreen_enabled);
    }

    draw_settings_card(ui, g, &ui->set_root_system,
                       ui->active_ctl == CTL_SET_SYSTEM);
    gfx_text(g, ui->set_root_system.x + 10 * u,
             ui->set_root_system.y + (card_h - 16 * u) / 2,
             "system", u, fg);
    draw_settings_row_value(ui, g, &ui->set_root_system, fs,
                            "diagnostics", 1);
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
    uint32_t fg = col(g, 226, 234, 242);
    uint32_t dim = col(g, 170, 183, 197);
    uint32_t accent = col(g, 110, 175, 255);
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

    /* brightness card */
    inner_x = x0 + cp;
    right = x0 + w - cp;
    r.x = x0; r.y = y; r.w = w; r.h = 68 * u;
    ui->set_card[0] = r;
    draw_settings_card(ui, g, &r, bright_active);
    gfx_text(g, inner_x, y + cp, "brightness", u, fg);
    if (avail)
        snprintf(val, sizeof(val), "%d/%d", raw, max);
    else
        snprintf(val, sizeof(val), "n/a");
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
    draw_button(ui, g, &ui->br_minus_rect, "-",
                ui->active_ctl == CTL_BR_MINUS);
    draw_button(ui, g, &ui->br_plus_rect, "+",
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
        draw_flat_slider(g, track_x0, row_y, track_w, th, fillw, knob_x,
                         u, col(g, 238, 243, 248));
    } else {
        gfx_round_rect(g, track_x0, row_y, track_w, th, max_int(4, 2 * u),
                       col(g, 31, 45, 61));
    }
    y += 68 * u + gap;

    /* screen off card */
    card_h = 68 * u + 8 * u + 16 * ls;
    r.x = x0; r.y = y; r.w = w; r.h = card_h;
    ui->set_card[1] = r;
    draw_settings_card(ui, g, &r, ui->active_ctl == CTL_TIMEOUT);
    gfx_text(g, inner_x, y + cp, "screen off", u, fg);
    cur_idx = timeout_index(ui->off_timeout);
    gfx_text(g, right - gfx_text_width(timeout_labels[cur_idx], u),
             y + cp, timeout_labels[cur_idx], u, accent);
    row_y = y + cp + 24 * u;
    span = w - 2 * cp;
    seg_gap = max_int(4, 2 * u);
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
        uint32_t sc = (i == cur_idx) ? col(g, 56, 124, 235) :
                                      col(g, 45, 59, 76);
        gfx_round_rect(g, sx, row_y, seg_w, th, max_int(4, 2 * u), sc);
        text_center(g, sx + seg_w / 2, row_y + th + 8 * u,
                    timeout_labels[i], ls, i == cur_idx ? fg : dim);
    }
    y += card_h + gap;

    /* bar height card */
    r.x = x0; r.y = y; r.w = w; r.h = 68 * u;
    ui->set_card[2] = r;
    draw_settings_card(ui, g, &r, bar_active);
    gfx_text(g, inner_x, y + cp, "bar height", u, fg);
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
    draw_button(ui, g, &ui->bar_minus_rect, "-",
                ui->active_ctl == CTL_BAR_MINUS);
    draw_button(ui, g, &ui->bar_plus_rect, "+",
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
    draw_flat_slider(g, track_x0, row_y, track_w, th, fillw, knob_x,
                     u, col(g, 238, 243, 248));
    y += 68 * u + gap;

    /* status bar margin card */
    r.x = x0; r.y = y; r.w = w; r.h = 68 * u;
    ui->set_card[3] = r;
    draw_settings_card(ui, g, &r, margin_active);
    gfx_text(g, inner_x, y + cp, "status margin", u, fg);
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
    draw_button(ui, g, &ui->margin_left_minus, "-",
                ui->active_ctl == CTL_MARGIN_L_MINUS);
    draw_button(ui, g, &ui->margin_left_plus, "+",
                ui->active_ctl == CTL_MARGIN_L_PLUS);
    draw_button(ui, g, &ui->margin_right_minus, "-",
                ui->active_ctl == CTL_MARGIN_R_MINUS);
    draw_button(ui, g, &ui->margin_right_plus, "+",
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
    gfx_round_rect(g, track_x0, row_y, track_w, th, max_int(4, 2 * u),
                   col(g, 31, 45, 61));
    if (track_w > th) {
        int half = (track_w - th) / 2;
        int lk = track_x0 + half * ui->status_margin_left /
                             STATUS_MARGIN_MAX;
        int rk = track_x1 - th - half * ui->status_margin_right /
                                    STATUS_MARGIN_MAX;
        int lw = lk + th - track_x0;
        int rw = track_x1 - rk;
        if (lw > 0)
            gfx_round_rect(g, track_x0, row_y, lw, th, max_int(4, 2 * u),
                           col(g, 56, 124, 235));
        if (rw > 0)
            gfx_round_rect(g, rk, row_y, rw, th, max_int(4, 2 * u),
                           col(g, 56, 124, 235));
        gfx_round_rect(g, lk, row_y, th, th, max_int(4, 2 * u),
                       col(g, 238, 243, 248));
        gfx_round_rect(g, rk, row_y, th, th, max_int(4, 2 * u),
                       col(g, 238, 243, 248));
    }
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
            size_t k = pos + 1;
            while (k <= len && k - pos < sizeof(buf)) {
                memcpy(buf, s + pos, k - pos);
                buf[k - pos] = 0;
                if (gfx_text_width(buf, scale) > maxw)
                    break;
                k++;
            }
            best = k - 1;
            if (best <= pos)
                best = pos + 1;
            if (best > len)
                best = len;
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
    uint32_t dim = col(g, 170, 183, 197);

    snprintf(lines[n++], sizeof(lines[0]), "display  %dx%d %dbpp  %.31s",
             ui->hw.fb_w, ui->hw.fb_h, ui->hw.fb_bpp, ui->hw.fb_id);
    if (ui->hw.touch_present)
        snprintf(lines[n++], sizeof(lines[0]), "touch    %.63s  %.79s",
                 ui->hw.touch_path, ui->hw.touch_name);
    else
        snprintf(lines[n++], sizeof(lines[0]), "touch    none");
    if (ui->sys.bat.present && ui->sys.bat.percent >= 0)
        snprintf(lines[n++], sizeof(lines[0]), "battery  %d%% %.23s",
                 ui->sys.bat.percent, ui->sys.bat.status);
    else if (ui->sys.bat.present)
        snprintf(lines[n++], sizeof(lines[0]), "battery  present");
    else
        snprintf(lines[n++], sizeof(lines[0]), "battery  not present");
    if (avail) {
        const char *bp = ui->sys.bright.path;
        if (strncmp(bp, "/sys/class/", 11) == 0)
            bp += 11;
        snprintf(lines[n++], sizeof(lines[0]), "backlight %.200s", bp);
    } else {
        snprintf(lines[n++], sizeof(lines[0]), "backlight unavailable");
    }
    if (ui->sys.has_ip)
        snprintf(lines[n++], sizeof(lines[0]), "network  %.15s %.15s",
                 ui->sys.ifname, ui->sys.ip);
    else
        snprintf(lines[n++], sizeof(lines[0]), "network  none");

    for (i = 0; i < n; i++)
        lines_n += wrapped_line_count(lines[i], w - 2 * cp, fs);
    card_h = 2 * cp + lines_n * 20 * fs;
    r.x = x0; r.y = y; r.w = w; r.h = card_h;
    draw_settings_card(ui, g, &r, 0);
    y += cp;
    for (i = 0; i < n; i++)
        y = draw_wrapped(g, x0 + cp, y, w - 2 * cp, lines[i], fs, dim);
}

static void render_settings(struct Ui *ui, struct Gfx *g)
{
    const char *title = ui->settings_page == 1 ? "display" :
                        ui->settings_page == 2 ? "system" : "setting";

    gfx_fill(g, 0, ui->status_h, ui->w, ui->h - ui->status_h,
             col(g, 18, 25, 34));
    draw_header(ui, g, title, 0);
    if (ui->settings_page == 1)
        render_settings_display(ui, g);
    else if (ui->settings_page == 2)
        render_settings_system(ui, g);
    else
        render_settings_root(ui, g);
}

static void draw_power_button(struct Ui *ui, struct Gfx *g,
                              const struct Rect *r, const char *label,
                              int disabled, int accent, int selected)
{
    int bfs = max_int(1, ui->u + (ui->u >= 2 ? 1 : 0));
    uint32_t bg, fg;

    if (disabled) {
        bg = col(g, 34, 42, 53);
        fg = col(g, 115, 126, 139);
    } else if (selected) {
        bg = col(g, 72, 146, 250);
        fg = col(g, 255, 255, 255);
    } else {
        bg = accent ? col(g, 56, 124, 235) : col(g, 40, 53, 68);
        fg = col(g, 235, 241, 248);
    }
    gfx_round_rect(g, r->x, r->y, r->w, r->h, max_int(6, 8 * ui->u), bg);
    text_center(g, r->x + r->w / 2,
                r->y + (r->h - 16 * bfs) / 2, label, bfs, fg);
}

static void draw_power_menu(struct Ui *ui, struct Gfx *g)
{
    int u = ui->u, w = ui->w, h = ui->h;
    int bw = w * 82 / 100;
    int pad = 16 * u, gap = 10 * u;
    int btn_h = 28 * u, btn_gap = 6 * u;
    int bfs = max_int(1, u + (u >= 2 ? 1 : 0));
    int title_h = 16 * bfs;
    int box_h, x, y, by;
    uint32_t fg = col(g, 235, 242, 248);

    gfx_fill(g, 0, 0, w, h, col(g, 8, 12, 18));
    if (ui->power_menu == 1) {
        static const char *const labels[4] = {
            "lock", "screen off", "reboot", "power off"
        };
        int i;
        int lock_disabled = !ui->lockscreen_enabled || ui->screen == SCR_LOCK;

        box_h = 2 * pad + title_h + gap + 4 * btn_h + 3 * btn_gap;
        x = (w - bw) / 2;
        y = (h - box_h) / 2;
        ui->pwr_panel.x = x;
        ui->pwr_panel.y = y;
        ui->pwr_panel.w = bw;
        ui->pwr_panel.h = box_h;
        gfx_round_rect(g, x, y, bw, box_h, 8 * u, col(g, 24, 33, 45));
        text_center(g, w / 2, y + pad, "power", bfs, fg);
        by = y + pad + title_h + gap;
        for (i = 0; i < 4; i++) {
            ui->pwr_btn[i].x = x + pad;
            ui->pwr_btn[i].y = by;
            ui->pwr_btn[i].w = bw - 2 * pad;
            ui->pwr_btn[i].h = btn_h;
            draw_power_button(ui, g, &ui->pwr_btn[i], labels[i],
                              i == 0 && lock_disabled, 0,
                              ui->active_ctl == CTL_PWR_BTN &&
                              ui->active_key == i);
            by += btn_h + btn_gap;
        }
    } else {
        const char *q = ui->power_menu == 2 ? "reboot?" : "power off?";
        int btn_w;

        box_h = 2 * pad + title_h + gap + btn_h;
        x = (w - bw) / 2;
        y = (h - box_h) / 2;
        ui->pwr_panel.x = x;
        ui->pwr_panel.y = y;
        ui->pwr_panel.w = bw;
        ui->pwr_panel.h = box_h;
        gfx_round_rect(g, x, y, bw, box_h, 8 * u, col(g, 24, 33, 45));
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
        draw_power_button(ui, g, &ui->pwr_cancel, "cancel", 0, 0,
                          ui->active_ctl == CTL_PWR_CANCEL);
        draw_power_button(ui, g, &ui->pwr_ok, "confirm", 0, 1,
                          ui->active_ctl == CTL_PWR_OK);
    }
}

static void draw_tab_close_confirm(struct Ui *ui, struct Gfx *g)
{
    int u = ui->u, w = ui->w, h = ui->h;
    int bw = w * 76 / 100;
    int pad = 16 * u, gap = 10 * u, title_h = 16 * u, btn_h = 24 * u;
    int box_h = 2 * pad + title_h + gap + btn_h;
    int x = (w - bw) / 2, y = (h - box_h) / 2, by, btn_w;
    uint32_t fg = col(g, 235, 242, 248);

    gfx_fill(g, 0, 0, w, h, col(g, 8, 12, 18));
    ui->tab_confirm_panel.x = x;
    ui->tab_confirm_panel.y = y;
    ui->tab_confirm_panel.w = bw;
    ui->tab_confirm_panel.h = box_h;
    gfx_round_rect(g, x, y, bw, box_h, 8 * u, col(g, 24, 33, 45));
    text_center(g, w / 2, y + pad, "close running tab?", u, fg);
    by = y + pad + title_h + gap;
    btn_w = (bw - 2 * pad - gap) / 2;
    ui->tab_confirm_cancel.x = x + pad;
    ui->tab_confirm_cancel.y = by;
    ui->tab_confirm_cancel.w = btn_w;
    ui->tab_confirm_cancel.h = btn_h;
    ui->tab_confirm_ok.x = x + pad + btn_w + gap;
    ui->tab_confirm_ok.y = by;
    ui->tab_confirm_ok.w = btn_w;
    ui->tab_confirm_ok.h = btn_h;
    draw_power_button(ui, g, &ui->tab_confirm_cancel, "cancel", 0, 0,
                      ui->active_ctl == CTL_TAB_CANCEL);
    draw_power_button(ui, g, &ui->tab_confirm_ok, "close", 0, 1,
                      ui->active_ctl == CTL_TAB_OK);
}

void ui_render(struct Ui *ui, struct Gfx *g)
{
    if (gfx_intersects(g, 0, ui->status_h, ui->w, ui->h - ui->status_h)) {
        switch (ui->screen) {
        case SCR_TERM:
            render_term(ui, g);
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
        draw_tab_close_confirm(ui, g);
}

/* ------------------------------------------------------------------ */
/* input handling                                                     */
/* ------------------------------------------------------------------ */

static char shift_char(char c)
{
    static const char *from = "1234567890-=[]\\;',./`";
    static const char *to = "!@#$%^&*()_+{}|:\"<>?~";
    const char *p = strchr(from, c);

    if (p)
        return to[p - from]; /* same length for both strings */
    if (c >= 'a' && c <= 'z')
        return (char)(c - 'a' + 'A');
    return c;
}

static int ctrl_char(char c)
{
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 1;
    if (c >= 'A' && c <= 'Z')
        return c - 'A' + 1;
    switch (c) {
    case '@': case ' ': return 0;
    case '[': return 27;
    case '\\': return 28;
    case ']': return 29;
    case '^': return 30;
    case '_': case '-': return 31;
    case '?': return 127;
    default: return -1;
    }
}

static void send_bytes(struct Ui *ui, const char *s, size_t n)
{
    if (!ACTIVE_TAB(ui)->sh.running)
        return;
    shell_write(&ACTIVE_TAB(ui)->sh, s, n);
}

static void key_press(struct Ui *ui, int idx)
{
    const struct KeyDef *d;
    char ch;

    if (idx < 0 || idx >= ui->key_count)
        return;
    d = ui->key_rects[idx].def;
    switch (d->code) {
    case K_SHIFT:
        ui->shift = !ui->shift;
        return;
    case K_CTRL:
        ui->ctrl = !ui->ctrl;
        return;
    case K_ALT:
        ui->alt = !ui->alt;
        return;
    case K_PAGE:
        ui->kb_page = ui->kb_page ? 0 : 1;
        ui->shift = 0;
        ui->active_key = -1;
        return;
    default:
        break;
    }

    ACTIVE_TAB(ui)->hist_view = 0;
    cursor_reset(ui);
    if (!ACTIVE_TAB(ui)->sh.running) {
        if (d->code == K_ENTER)
            term_restart(ui);
        ui->shift = 0;
        ui->ctrl = 0;
        ui->alt = 0;
        return;
    }

    if (ui->alt)
        send_bytes(ui, "\x1b", 1);
    switch (d->code) {
    case K_CHAR:
        ch = d->label[0];
        if (ui->shift)
            ch = shift_char(ch);
        if (ui->ctrl) {
            int c = ctrl_char(ch);
            if (c >= 0)
                ch = (char)c;
        }
        send_bytes(ui, &ch, 1);
        break;
    case K_BACKSPACE:
        send_bytes(ui, "\x7f", 1);
        break;
    case K_ENTER:
        send_bytes(ui, "\r", 1);
        break;
    case K_ESC:
        send_bytes(ui, "\x1b", 1);
        break;
    case K_TAB:
        send_bytes(ui, "\t", 1);
        break;
    case K_HOME:
        send_bytes(ui, "\x1b[H", 3);
        break;
    case K_END:
        send_bytes(ui, "\x1b[F", 3);
        break;
    case K_UP:
        send_bytes(ui, "\x1b[A", 3);
        break;
    case K_DOWN:
        send_bytes(ui, "\x1b[B", 3);
        break;
    case K_LEFT:
        send_bytes(ui, "\x1b[D", 3);
        break;
    case K_RIGHT:
        send_bytes(ui, "\x1b[C", 3);
        break;
    case K_F1:
        send_bytes(ui, "\x1bOP", 3);
        break;
    case K_F2:
        send_bytes(ui, "\x1bOQ", 3);
        break;
    case K_F3:
        send_bytes(ui, "\x1bOR", 3);
        break;
    case K_F4:
        send_bytes(ui, "\x1bOS", 3);
        break;
    case K_F5:
        send_bytes(ui, "\x1b[15~", 5);
        break;
    case K_F6:
        send_bytes(ui, "\x1b[17~", 5);
        break;
    case K_F7:
        send_bytes(ui, "\x1b[18~", 5);
        break;
    case K_F8:
        send_bytes(ui, "\x1b[19~", 5);
        break;
    case K_F9:
        send_bytes(ui, "\x1b[20~", 5);
        break;
    case K_F10:
        send_bytes(ui, "\x1b[21~", 5);
        break;
    case K_F11:
        send_bytes(ui, "\x1b[23~", 5);
        break;
    case K_F12:
        send_bytes(ui, "\x1b[24~", 5);
        break;
    default:
        break;
    }
    ui->shift = 0;
    ui->ctrl = 0;
    ui->alt = 0;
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
    calc_term_geom(ui);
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

static void open_term(struct Ui *ui)
{
    ui->screen = SCR_TERM;
    ui->kb_visible = 1;
    ui->kb_page = 0;
    ui->shift = ui->ctrl = ui->alt = 0;
    ACTIVE_TAB(ui)->hist_view = 0;
    ui->term_scroll_drag = 0;
    ui->active_ctl = CTL_NONE;
    ui->active_key = -1;
    if (!ACTIVE_TAB(ui)->started)
        term_ensure(ui);
    else
        term_sync(ui, 1);
    cursor_reset(ui);
    ui_mark_all(ui);
}

static void toggle_keyboard(struct Ui *ui)
{
    ui->kb_visible = !ui->kb_visible;
    ui->active_key = -1;
    ui->term_scroll_drag = 0;
    term_sync(ui, 1);
    ui_mark_all(ui);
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

static void tab_confirm_select(struct Ui *ui, int x, int y)
{
    int ctl = CTL_TAB_CANCEL;

    if (rect_contains(&ui->tab_confirm_panel, x, y)) {
        ctl = CTL_NONE;
        if (rect_contains(&ui->tab_confirm_cancel, x, y))
            ctl = CTL_TAB_CANCEL;
        else if (rect_contains(&ui->tab_confirm_ok, x, y))
            ctl = CTL_TAB_OK;
    }
    if (ctl != ui->active_ctl) {
        ui->active_ctl = ctl;
        ui->active_key = -1;
        ui_mark_all(ui);
    }
}

static void tab_confirm_commit(struct Ui *ui)
{
    int ctl = ui->active_ctl;
    int idx = ui->tab_close_index;

    ui->active_ctl = CTL_NONE;
    ui->active_key = -1;
    if (ctl == CTL_TAB_OK) {
        ui->tab_close_confirm = 0;
        ui->tab_close_index = -1;
        term_close_tab(ui, idx);
    } else if (ctl == CTL_TAB_CANCEL) {
        ui->tab_close_confirm = 0;
        ui->tab_close_index = -1;
        ui_mark_all(ui);
    }
}

static void tab_close_request(struct Ui *ui, int idx)
{
    if (idx < 0 || idx >= ui->tab_count)
        return;
    if (term_tab_busy(ui, idx)) {
        ui->tab_close_confirm = 1;
        ui->tab_close_index = idx;
        ui->active_ctl = CTL_NONE;
        ui->active_key = -1;
        ui_mark_all(ui);
        return;
    }
    term_close_tab(ui, idx);
}

static int icon_index_at(struct Ui *ui, int x, int y)
{
    int i;
    for (i = 0; i < 3; i++) {
        if (rect_contains(&ui->icon_rect[i], x, y))
            return i;
    }
    return -1;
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

    /* Screen is blanked: two taps within WAKE_DOUBLE_TAP_MS are needed.
     * The first tap only arms the wake; the second wakes to the lock
     * screen without pressing or dragging anything. */
    if (ui->screen_off) {
        long long now = ui_now_ms();

        if (ui->wake_tap_armed && now - ui->wake_tap_ms <= WAKE_DOUBLE_TAP_MS) {
            ui->wake_tap_armed = 0;
            ui->wake_touch_active = 0;
            ui->screen_off = 0;
            if (ui->sys.bright.available && ui->saved_brightness > 0)
                sysinfo_set_brightness_raw(&ui->sys, ui->saved_brightness);
            ui->dimmed = 0;
            if (ui->lockscreen_enabled)
                relock_now(ui);
            cursor_reset(ui);
            ui_mark_all(ui);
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
        tab_confirm_select(ui, x, y);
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
        if (rect_contains(&ui->back_rect, x, y)) {
            ui->active_ctl = CTL_BACK;
            ui_mark_all(ui);
            return;
        }
        if (rect_contains(&ui->kb_toggle_rect, x, y)) {
            ui->active_ctl = CTL_KBTOGGLE;
            ui_mark_all(ui);
            return;
        }
        if (y >= ui->status_h + ui->header_h &&
            y < ui->status_h + ui->header_h + ui->tab_h) {
            int ctl, key;
            tab_hit(ui, x, y, &ctl, &key);
            if (ctl != CTL_NONE) {
                ui->active_ctl = ctl;
                ui->active_key = key;
                ui_mark_all(ui);
            }
            return;
        }
        if (ui->kb_visible) {
            int i;
            for (i = 0; i < ui->key_count; i++) {
                if (rect_contains(&ui->key_rects[i].r, x, y)) {
                    ui->active_ctl = CTL_KEY;
                    ui->active_key = i;
                    ui_mark_all(ui);
                    return;
                }
            }
        }
        /* Scrollbar only exists after the user has scrolled up. */
        if (ACTIVE_TAB(ui)->hist_view > 0 && ui->term_sb_w > 0 && ui->term_sb_h > 0 &&
            x >= ui->term_sb_x - 2 * ui->u &&
            x <= ui->term_sb_x + ui->term_sb_w + 2 * ui->u &&
            y >= ui->term_sb_y && y < ui->term_sb_y + ui->term_sb_h) {
            int th = term_sb_thumb_h(ui);
            int ty = term_sb_thumb_y(ui, th);
            ui->active_ctl = CTL_SCROLLBAR;
            ui->term_sb_drag = 1;
            if (th > 0 && y >= ty && y < ty + th) {
                ui->term_sb_grab = y - ty;
            } else {
                ui->term_sb_grab = th / 2;
                term_sb_scroll_to(ui, y - th / 2);
            }
            return;
        }
        if (y >= ui->term_text_top && y < ui->term_text_bottom) {
            ui->active_ctl = CTL_SCROLL;
            ui->term_scroll_drag = 1;
            ui->term_last_y = y;
            ui->term_scroll_accum = 0;
        }
        return;
    }

    /* settings */
    if (rect_contains(&ui->back_rect, x, y)) {
        ui->active_ctl = CTL_BACK;
        ui_mark_all(ui);
        return;
    }
    if (ui->settings_page == 0) {
        if (rect_contains(&ui->set_root_display, x, y)) {
            ui->active_ctl = CTL_SET_DISPLAY;
            ui_mark_all(ui);
        } else if (rect_contains(&ui->set_root_lock, x, y) ||
                   rect_contains(&ui->lock_switch_rect, x, y)) {
            ui->active_ctl = CTL_LOCKSWITCH;
            ui_mark_all(ui);
        } else if (rect_contains(&ui->set_root_system, x, y)) {
            ui->active_ctl = CTL_SET_SYSTEM;
            ui_mark_all(ui);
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
    if (ui->tab_close_confirm) {
        tab_confirm_select(ui, x, y);
        return;
    }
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
    case CTL_SCROLLBAR:
        term_sb_scroll_to(ui, y - ui->term_sb_grab);
        return;
    case CTL_SCROLL: {
        int line = 16 * ui->term_fs;
        int delta = y - ui->term_last_y;
        int old_view = ACTIVE_TAB(ui)->hist_view;

        ui->term_last_y = y;
        ui->term_scroll_accum += delta;
        while (ui->term_scroll_accum >= line &&
               ACTIVE_TAB(ui)->hist_view < ACTIVE_TAB(ui)->vt.hist_count) {
            ACTIVE_TAB(ui)->hist_view++;
            ui->term_scroll_accum -= line;
        }
        while (ui->term_scroll_accum <= -line && ACTIVE_TAB(ui)->hist_view > 0) {
            ACTIVE_TAB(ui)->hist_view--;
            ui->term_scroll_accum += line;
        }
        if (ui->term_scroll_accum > line)
            ui->term_scroll_accum = line;
        if (ui->term_scroll_accum < -line)
            ui->term_scroll_accum = -line;
        if (ACTIVE_TAB(ui)->hist_view != old_view) {
            cursor_reset(ui);
            mark_term_scroll(ui);
        }
        return;
    }
    case CTL_KEY: {
        int i, key = -1;
        for (i = 0; i < ui->key_count; i++) {
            if (rect_contains(&ui->key_rects[i].r, x, y)) {
                key = i;
                break;
            }
        }
        if (key != ui->active_key) {
            ui->active_key = key;
            ui_mark_all(ui);
        }
        return;
    }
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
    case CTL_KBTOGGLE:
        if (!rect_contains(&ui->kb_toggle_rect, x, y)) {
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
    case CTL_SET_DISPLAY:
        if (!rect_contains(&ui->set_root_display, x, y)) {
            ui->active_ctl = CTL_NONE;
            ui_mark_all(ui);
        }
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
    case CTL_TAB:
    case CTL_TAB_CLOSE:
    case CTL_TAB_ADD: {
        int ctl, key;
        tab_hit(ui, x, y, &ctl, &key);
        if (ctl != ui->active_ctl || key != ui->active_key) {
            ui->active_ctl = ctl;
            ui->active_key = key;
            ui_mark_all(ui);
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
    if (ui->tab_close_confirm) {
        tab_confirm_commit(ui);
        return;
    }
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
    case CTL_KEY:
        if (key >= 0)
            key_press(ui, key);
        ui->active_ctl = CTL_NONE;
        ui->active_key = -1;
        ui_mark_all(ui);
        return;
    case CTL_ICON:
        if (key == 0) {
            open_term(ui);
        } else if (key == 1) {
            ui->screen = SCR_SETTINGS;
            ui->settings_page = 0;
            ui_mark_all(ui);
        } else if (key == 2) {
            ui->calib_requested = 1;
        }
        break;
    case CTL_BACK:
        if (ui->screen == SCR_SETTINGS && ui->settings_page != 0) {
            ui->settings_page = 0;
            ui_mark_all(ui);
        } else {
            ui->screen = SCR_HOME;
            ui->settings_page = 0;
            ui_mark_all(ui);
        }
        break;
    case CTL_SET_DISPLAY:
        if (ui->screen == SCR_SETTINGS) {
            ui->settings_page = 1;
            ui_mark_all(ui);
        }
        break;
    case CTL_SET_SYSTEM:
        if (ui->screen == SCR_SETTINGS) {
            ui->settings_page = 2;
            ui_mark_all(ui);
        }
        break;
    case CTL_KBTOGGLE:
        toggle_keyboard(ui);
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
    case CTL_SCROLL:
        break;
    case CTL_SCROLLBAR:
        ui->term_sb_drag = 0;
        mark_term_scroll(ui);
        break;
    case CTL_TAB:
        if (key >= 0)
            term_activate_tab(ui, key);
        break;
    case CTL_TAB_CLOSE:
        if (key >= 0)
            tab_close_request(ui, key);
        break;
    case CTL_TAB_ADD:
        if (ui->tab_count < TERM_MAX_TABS)
            term_add_tab(ui);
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
