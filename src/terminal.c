#include "ui.h"
#include "build_config.h"
#include "theme.h"
#include "keyboard.h"
#include "terminal.h"
#include "ui_kit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui_internal.h"
#if CONFIG_APP_TERM

static void mark_term_scroll(struct Ui *ui)
{
    ui_mark_dirty(ui, 0, ui->status_h, ui->w,
                  ui->term_text_bottom - ui->status_h);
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

void terminal_cursor_reset(struct Ui *ui)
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

void terminal_cursor_blink_tick(struct Ui *ui)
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

void terminal_calc_geom(struct Ui *ui)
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
    terminal_calc_geom(ui);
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

    terminal_calc_geom(ui);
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
    terminal_calc_geom(ui);
    term_sync(ui, 0);
    terminal_cursor_reset(ui);
    ui_mark_all(ui);
}

static int term_add_tab(struct Ui *ui)
{
    int idx;

    terminal_calc_geom(ui);
    if (ui->tab_count >= TERM_MAX_TABS)
        return -1;
    idx = ui->tab_count;
    memset(&ui->tabs[idx], 0, sizeof(ui->tabs[idx]));
    ui->tabs[idx].sh.fd = -1;
    ui->tab_count++;
    ui->active_tab = idx;
    term_tab_start(ui, idx);
    term_reset_drag(ui);
    terminal_cursor_reset(ui);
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
    terminal_calc_geom(ui);
    term_sync(ui, 0);
    terminal_cursor_reset(ui);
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
            terminal_cursor_reset(ui);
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

void terminal_resize_all(struct Ui *ui)
{
    int i, active = ui->active_tab;

    for (i = 0; i < ui->tab_count; i++) {
        ui->active_tab = i;
        terminal_calc_geom(ui);
        term_sync(ui, 0);
    }
    ui->active_tab = active;
    terminal_calc_geom(ui);
}

void terminal_init(struct Ui *ui)
{
    int i;

    ui->tab_close_index = -1;
    ui->term_fs = max_int(2, ui->u - 1);
    ui->term_cols = 0;
    ui->term_rows = 0;
    for (i = 0; i < TERM_MAX_TABS; i++) {
        ui->tabs[i].sh.fd = -1;
        ui->tabs[i].sh.pid = 0;
    }
    terminal_cursor_reset(ui);
    terminal_calc_geom(ui);
}

void terminal_free(struct Ui *ui)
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
        terminal_cursor_reset(ui);
        mark_term_scroll(ui);
    }
}

static void draw_term_scrollbar(struct Ui *ui, struct Gfx *g)
{
    int x = ui->term_sb_x, y = ui->term_sb_y;
    int w = ui->term_sb_w, h = ui->term_sb_h;
    int rad, th;
    uint32_t track = theme_col(g, &fb_theme.track);
    uint32_t thumb = theme_col(g, &fb_theme.accent);

    if (w <= 0 || h <= 0)
        return;
    if (ACTIVE_TAB(ui)->hist_view <= 0 && !ui->term_sb_drag)
        return;
    rad = UI_RADIUS_U * ui->u;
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
    uint32_t bar_bg = theme_col(g, &fb_theme.tab);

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
             theme_col(g, &fb_theme.line));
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
        uint32_t bg = selected ? theme_col(g, &fb_theme.accent) :
                      active ? theme_col(g, &fb_theme.control) : theme_col(g, &fb_theme.tab_inactive);
        uint32_t fg = (active || selected) ? theme_col(g, &fb_theme.bright) :
                                            theme_col(g, &fb_theme.dim);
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
                       ui_radius(ui), bg);
        if (close_sel) {
            int hs = min_int(close_w, tab_h2 - 4 * u);
            gfx_round_rect(g, close_x, tab_y + (tab_h2 - hs) / 2, close_w,
                           hs, ui_radius(ui), theme_col(g, &fb_theme.accent));
        }
        snprintf(label, sizeof(label), "term %d", i + 1);
        gfx_text(g, label_x, tab_y + (tab_h2 - 16 * tab_fs) / 2,
                 label, tab_fs, fg);
        text_center(g, close_x + close_w / 2,
                    tab_y + (tab_h2 - 16 * tab_fs) / 2, "x", tab_fs,
                    close_sel ? theme_col(g, &fb_theme.white) : fg);
        x += tab_w;
    }
    ui->tab_add_rect.x = ui->w - pad - add_w;
    ui->tab_add_rect.y = tab_y;
    ui->tab_add_rect.w = add_w;
    ui->tab_add_rect.h = add_h;
    {
        int disabled = count >= TERM_MAX_TABS;
        int selected = ui->active_ctl == CTL_TAB_ADD;
        uint32_t bg = disabled ? theme_col(g, &fb_theme.control_dim) :
                      selected ? theme_col(g, &fb_theme.accent_hi) : theme_col(g, &fb_theme.control);
        int fs = add_h / 16;
        if (fs < 1)
            fs = 1;
        if (fs > u + 2)
            fs = u + 2;
        gfx_round_rect(g, ui->tab_add_rect.x, ui->tab_add_rect.y, add_w,
                       add_h, ui_radius(ui), bg);
        text_center(g, ui->tab_add_rect.x + add_w / 2,
                    ui->tab_add_rect.y + (add_h - 16 * fs) / 2, "+", fs,
                    disabled ? col(g, 110, 122, 136) :
                               theme_col(g, &fb_theme.bright));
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

void terminal_render(struct Ui *ui, struct Gfx *g)
{
    char title[32];

    gfx_fill(g, 0, ui->status_h, ui->w, ui->h - ui->status_h,
             theme_col(g, &fb_theme.term_bg));
    if (!ACTIVE_TAB(ui)->started)
        term_ensure(ui);
    term_sync(ui, 0);
    if (gfx_intersects(g, 0, ui->status_h, ui->w, ui->header_h)) {
        if (ACTIVE_TAB(ui)->hist_view > 0)
            snprintf(title, sizeof(title), "term -%d", ACTIVE_TAB(ui)->hist_view);
        else
            snprintf(title, sizeof(title), "term");
        ui_kit_header(ui, g, title, CONFIG_APP_KEYBOARD ? 1 : 0);
    }
    render_tab_bar(ui, g);
    if (gfx_intersects(g, 0, ui->term_text_top, ui->w,
                       ui->term_text_bottom - ui->term_text_top)) {
        vt_render(&ACTIVE_TAB(ui)->vt, g, ui->term_x, ui->term_y, ui->term_fs,
                  ACTIVE_TAB(ui)->hist_view, ui->cursor_on);
        draw_term_scrollbar(ui, g);
    }
    keyboard_render(ui, g);
}

void terminal_render_tab_close_confirm(struct Ui *ui, struct Gfx *g)
{
    int u = ui->u, w = ui->w, h = ui->h;
    int bw = w * 76 / 100;
    int pad = 16 * u, gap = 10 * u, title_h = 16 * u, btn_h = 24 * u;
    int box_h = 2 * pad + title_h + gap + btn_h;
    int x = (w - bw) / 2, y = (h - box_h) / 2, by, btn_w;
    uint32_t fg = theme_col(g, &fb_theme.bright);

    gfx_fill(g, 0, 0, w, h, col(g, 8, 12, 18));
    ui->tab_confirm_panel.x = x;
    ui->tab_confirm_panel.y = y;
    ui->tab_confirm_panel.w = bw;
    ui->tab_confirm_panel.h = box_h;
    gfx_round_rect(g, x, y, bw, box_h, ui_radius(ui), theme_col(g, &fb_theme.panel));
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
    ui_kit_power_button(ui, g, &ui->tab_confirm_cancel, "cancel", 0, 0,
                      ui->active_ctl == CTL_TAB_CANCEL);
    ui_kit_power_button(ui, g, &ui->tab_confirm_ok, "close", 0, 1,
                      ui->active_ctl == CTL_TAB_OK);
}

struct TerminalKeySink {
    struct TermTab *tab;
};

static void terminal_key_sink(void *ctx, const char *s, size_t n)
{
    struct TerminalKeySink *k = ctx;

    if (!s || n == 0 || !k->tab->sh.running)
        return;
    shell_write(&k->tab->sh, s, n);
}

void terminal_key_press(struct Ui *ui, int idx)
{
    struct TermTab *t = ACTIVE_TAB(ui);
    struct TerminalKeySink k;
    int result;

    if (idx < 0 || idx >= ui->key_count)
        return;
    k.tab = t;
    result = keyboard_press(ui, idx, terminal_key_sink, &k);
    if (result == KB_RESULT_NONE)
        return;
    t->hist_view = 0;
    terminal_cursor_reset(ui);
    if (!t->sh.running && result == KB_RESULT_ENTER)
        term_restart(ui);
}

void terminal_open(struct Ui *ui)
{
    ui->screen = SCR_TERM;
    ui->kb_visible = CONFIG_APP_KEYBOARD ? 1 : 0;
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
    terminal_cursor_reset(ui);
    ui_mark_all(ui);
}

void terminal_toggle_keyboard(struct Ui *ui)
{
    if (!CONFIG_APP_KEYBOARD)
        return;
    ui->kb_visible = !ui->kb_visible;
    ui->active_key = -1;
    ui->term_scroll_drag = 0;
    term_sync(ui, 1);
    ui_mark_all(ui);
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

int terminal_touch_down(struct Ui *ui, int x, int y)
{
    if (ui->tab_close_confirm) {
        tab_confirm_select(ui, x, y);
        return 1;
    }
    if (rect_contains(&ui->back_rect, x, y)) {
        ui->active_ctl = CTL_BACK;
        ui_mark_all(ui);
        return 1;
    }
    if (CONFIG_APP_KEYBOARD &&
        rect_contains(&ui->kb_toggle_rect, x, y)) {
        ui->active_ctl = CTL_KBTOGGLE;
        ui_mark_all(ui);
        return 1;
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
        return 1;
    }
    if (ui->kb_visible) {
        int i = keyboard_key_at(ui, x, y);
        if (i >= 0) {
            ui->active_ctl = CTL_KEY;
            ui->active_key = i;
            ui_mark_all(ui);
            return 1;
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
        return 1;
    }
    if (y >= ui->term_text_top && y < ui->term_text_bottom) {
        ui->active_ctl = CTL_SCROLL;
        ui->term_scroll_drag = 1;
        ui->term_last_y = y;
        ui->term_scroll_accum = 0;
    }
    return 1;
}

int terminal_touch_move(struct Ui *ui, int x, int y)
{
    if (ui->screen != SCR_TERM)
        return 0;
    if (ui->tab_close_confirm) {
        tab_confirm_select(ui, x, y);
        return 1;
    }
    switch (ui->active_ctl) {
    case CTL_KEY: {
        int key = keyboard_key_at(ui, x, y);
        if (key != ui->active_key) {
            ui->active_key = key;
            ui_mark_all(ui);
        }
        return 1;
    }
    case CTL_KBTOGGLE:
        if (!rect_contains(&ui->kb_toggle_rect, x, y)) {
            ui->active_ctl = CTL_NONE;
            ui_mark_all(ui);
        }
        return 1;
    case CTL_SCROLLBAR:
        term_sb_scroll_to(ui, y - ui->term_sb_grab);
        return 1;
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
            terminal_cursor_reset(ui);
            mark_term_scroll(ui);
        }
        return 1;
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
        return 1;
    }
    default:
        return 0;
    }
}

int terminal_touch_up(struct Ui *ui, int x, int y)
{
    int ctl = ui->active_ctl, key = ui->active_key;

    if (ui->screen != SCR_TERM)
        return 0;

    (void)x;
    (void)y;
    if (ui->tab_close_confirm) {
        tab_confirm_commit(ui);
        return 1;
    }
    switch (ctl) {
    case CTL_KEY:
        if (key >= 0)
            terminal_key_press(ui, key);
        ui->active_ctl = CTL_NONE;
        ui->active_key = -1;
        ui_mark_all(ui);
        return 1;
    case CTL_KBTOGGLE:
        terminal_toggle_keyboard(ui);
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
        return 0;
    }
    ui->active_ctl = CTL_NONE;
    ui->active_key = -1;
    ui->slider_drag = 0;
    ui->timeout_drag = 0;
    ui->term_scroll_drag = 0;
    ui->term_sb_drag = 0;
    return 1;
}
#else /* !CONFIG_APP_TERM */

/* Terminal app disabled: keep the core UI and pty hooks linkable. */
void terminal_init(struct Ui *ui) { (void)ui; }
void terminal_free(struct Ui *ui) { (void)ui; }
void terminal_calc_geom(struct Ui *ui) { (void)ui; }
void terminal_resize_all(struct Ui *ui) { (void)ui; }
void terminal_render(struct Ui *ui, struct Gfx *g) { (void)ui; (void)g; }
void terminal_render_tab_close_confirm(struct Ui *ui, struct Gfx *g)
{
    (void)ui;
    (void)g;
}
void terminal_open(struct Ui *ui) { (void)ui; }
void terminal_toggle_keyboard(struct Ui *ui) { (void)ui; }
void terminal_cursor_reset(struct Ui *ui) { (void)ui; }
void terminal_cursor_blink_tick(struct Ui *ui) { (void)ui; }
void terminal_key_press(struct Ui *ui, int idx) { (void)ui; (void)idx; }
int terminal_touch_down(struct Ui *ui, int x, int y)
{
    (void)ui; (void)x; (void)y; return 0;
}
int terminal_touch_move(struct Ui *ui, int x, int y)
{
    (void)ui; (void)x; (void)y; return 0;
}
int terminal_touch_up(struct Ui *ui, int x, int y)
{
    (void)ui; (void)x; (void)y; return 0;
}
int ui_cursor_blink_active(const struct Ui *ui) { (void)ui; return 0; }
int ui_term_fd(const struct Ui *ui) { (void)ui; return -1; }
int ui_term_pump(struct Ui *ui) { (void)ui; return 0; }
int ui_term_fd_at(const struct Ui *ui, int idx) { (void)ui; (void)idx; return -1; }
int ui_term_pump_at(struct Ui *ui, int idx) { (void)ui; (void)idx; return 0; }

#endif /* CONFIG_APP_TERM */
