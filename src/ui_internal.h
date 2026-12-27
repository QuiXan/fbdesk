#ifndef FBDESK_UI_INTERNAL_H
#define FBDESK_UI_INTERNAL_H

#include "ui.h"

/* Layout constants and small helpers shared by the core UI, the terminal and
 * the on-screen keyboard.  This header is internal to the fbdesk sources. */
#define KB_ROWS 6
#define KB_COLS 13
#define SLIDER_TH_U 24
#define UI_RADIUS_U 8
#define ACTIVE_TAB(ui) (&(ui)->tabs[(ui)->active_tab])

static inline int ui_radius(const struct Ui *ui)
{
    return UI_RADIUS_U * ui->u;
}

static inline uint32_t col(struct Gfx *g, int r, int gc, int b)
{
    return gfx_rgb(g, (uint8_t)r, (uint8_t)gc, (uint8_t)b);
}

static inline int min_int(int a, int b)
{
    return a < b ? a : b;
}

static inline int max_int(int a, int b)
{
    return a > b ? a : b;
}

static inline void text_center(struct Gfx *g, int cx, int y, const char *s,
                               int scale, uint32_t color)
{
    gfx_text(g, cx - gfx_text_width(s, scale) / 2, y, s, scale, color);
}

long long ui_now_ms(void);

#endif
