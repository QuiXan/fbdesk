#include "ui.h"
#include "theme.h"
#include "ui_kit.h"
#include "ui_internal.h"
#include "lang.h"

void ui_kit_slider(struct Gfx *g, int x, int y, int w, int th,
                   int fillw, int knob_x, int u, uint32_t handle)
{
    int rad = UI_RADIUS_U * u;

    gfx_round_rect(g, x, y, w, th, rad, theme_col(g, &fb_theme.track));
    if (fillw > 0)
        gfx_round_rect(g, x, y, fillw, th, rad,
                       theme_col(g, &fb_theme.accent));
    gfx_round_rect(g, knob_x, y, th, th, rad, handle);
}

void ui_kit_header(struct Ui *ui, struct Gfx *g, const char *title,
                   int kb_toggle)
{
    int u = ui->u, y0 = ui->status_h, h = ui->header_h;
    int fs = max_int(1, u);
    uint32_t fg = theme_col(g, &fb_theme.fg);
    uint32_t accent = theme_col(g, &fb_theme.accent_hi);
    const char *back = T("< back");
    int tw = gfx_text_width(back, fs);

    gfx_fill(g, 0, y0, ui->w, h, theme_col(g, &fb_theme.header));
    gfx_fill(g, 0, y0 + h - 1, ui->w, 1, theme_col(g, &fb_theme.line));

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
        const char *s = T(ui->kb_visible ? "hide" : "kb");
        tw = gfx_text_width(s, fs);
        ui->kb_toggle_rect.x = ui->w - 10 * u - (tw + 16 * u);
        ui->kb_toggle_rect.y = y0 + 5 * u;
        ui->kb_toggle_rect.w = tw + 16 * u;
        ui->kb_toggle_rect.h = h - 10 * u;
        gfx_text(g, ui->kb_toggle_rect.x + 8 * u, y0 + (h - 16 * fs) / 2, s,
                 fs, ui->active_ctl == CTL_KBTOGGLE ? accent : fg);
    }
}

void ui_kit_button(struct Ui *ui, struct Gfx *g, const struct Rect *r,
                   const char *label, int lit)
{
    uint32_t bg = lit ? theme_col(g, &fb_theme.accent) :
                        theme_col(g, &fb_theme.control);
    uint32_t fg = theme_col(g, &fb_theme.bright);
    int u = ui->u;
    int fs = u;
    int tw = gfx_text_width(label, fs);

    gfx_round_rect(g, r->x, r->y, r->w, r->h, ui_radius(ui), bg);
    gfx_text(g, r->x + (r->w - tw) / 2, r->y + (r->h - 16 * fs) / 2,
             label, fs, fg);
}

void ui_kit_card(struct Ui *ui, struct Gfx *g, const struct Rect *r,
                 int active)
{
    int rad = ui_radius(ui);
    int bw = max_int(2, ui->u);
    uint32_t border = active ? theme_col(g, &fb_theme.accent) :
                               theme_col(g, &fb_theme.border);
    uint32_t bg = theme_col(g, &fb_theme.panel);

    gfx_round_rect(g, r->x, r->y, r->w, r->h, rad, border);
    gfx_round_rect(g, r->x + bw, r->y + bw, r->w - 2 * bw,
                   r->h - 2 * bw, max_int(4, rad - bw), bg);
}

void ui_kit_switch(struct Ui *ui, struct Gfx *g, int sx, int sy,
                   int sw, int sh, int on)
{
    int knob = 16 * ui->u;
    int rad = ui_radius(ui);
    int kx;

    if (on) {
        gfx_round_rect(g, sx, sy, sw, sh, rad,
                       theme_col(g, &fb_theme.accent));
        kx = sx + sw - knob - 2 * ui->u;
    } else {
        gfx_round_rect(g, sx, sy, sw, sh, rad,
                       theme_col(g, &fb_theme.track_off));
        kx = sx + 2 * ui->u;
    }
    gfx_round_rect(g, kx, sy + 2 * ui->u, knob, knob, rad,
                   on ? theme_col(g, &fb_theme.bright) :
                        col(g, 160, 170, 180));
}

static void power_button_draw(struct Ui *ui, struct Gfx *g,
                              const struct Rect *r, const char *label,
                              int disabled, int style, int selected,
                              int radius, int large_text)
{
    int bfs = max_int(1, ui->u + (ui->u >= 2 ? 1 : 0));
    uint32_t bg, fg;

    if (large_text) {
        /* Size the label as a percentage of the square button so the four
         * power actions stay legible without relying on a fixed scale. */
        bfs = max_int(1, r->h * 34 / (100 * 16));
        while (bfs > 1 &&
               gfx_text_width(label, bfs) > r->w - 16 * ui->u)
            bfs--;
    }

    if (disabled) {
        bg = theme_col(g, &fb_theme.control_dim);
        fg = col(g, 115, 126, 139);
    } else if (selected) {
        bg = theme_col(g, &fb_theme.accent_hi);
        fg = theme_col(g, &fb_theme.white);
    } else if (style == 2) {
        bg = theme_col(g, &fb_theme.danger);
        fg = theme_col(g, &fb_theme.white);
    } else if (style == 1) {
        bg = theme_col(g, &fb_theme.accent);
        fg = theme_col(g, &fb_theme.bright);
    } else {
        bg = theme_col(g, &fb_theme.control);
        fg = theme_col(g, &fb_theme.bright);
    }
    gfx_round_rect(g, r->x, r->y, r->w, r->h, radius, bg);
    text_center(g, r->x + r->w / 2,
                r->y + (r->h - 16 * bfs) / 2, label, bfs, fg);
}

void ui_kit_power_button(struct Ui *ui, struct Gfx *g, const struct Rect *r,
                         const char *label, int disabled, int style,
                         int selected)
{
    power_button_draw(ui, g, r, label, disabled, style, selected,
                      ui_radius(ui), 0);
}

void ui_kit_power_button_square(struct Ui *ui, struct Gfx *g,
                                const struct Rect *r, const char *label,
                                int disabled, int style, int selected)
{
    power_button_draw(ui, g, r, label, disabled, style, selected,
                      ui_radius(ui), 1);
}
