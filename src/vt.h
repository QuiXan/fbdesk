#ifndef FBDESK_VT_H
#define FBDESK_VT_H

#include <stddef.h>
#include <stdint.h>

#include "gfx.h"

#define VT_MAX_COLS 320
#define VT_MAX_ROWS 200
#define VT_HIST_LINES 256

struct VtCell {
    uint8_t ch;
    uint8_t attr;            /* low nibble = fg, high nibble = bg */
};

struct Vt {
    int cols, rows;
    struct VtCell *grid;

    int cx, cy;
    int top, bot;            /* inclusive scroll region */
    int attr;
    int wrap_pending;
    int cursor_visible;

    struct VtCell *hist;
    int hist_cap;
    int hist_count;          /* number of valid lines, 0..hist_cap */
    int hist_next;           /* ring slot to write next */

    /* escape parser */
    int state;
    int csi_vals[16];
    int csi_n;
    int csi_priv;
    int csi_param_seen;
    int utf8_need;
    uint32_t utf8_cp;
    int saved_x, saved_y, saved_attr;
};

void vt_init(struct Vt *vt, int cols, int rows);
void vt_free(struct Vt *vt);
/* returns 1 if the screen was cleared because cols changed */
int vt_resize(struct Vt *vt, int cols, int rows);
void vt_reset(struct Vt *vt);
void vt_feed(struct Vt *vt, const unsigned char *buf, size_t len);
int vt_max_scroll(const struct Vt *vt);
void vt_render(struct Vt *vt, struct Gfx *g, int x, int y, int font_scale,
               int hist_view, int focused);

#endif
