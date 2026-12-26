#include "vt.h"

#include <stdlib.h>
#include <string.h>

enum {
    ST_NORMAL = 0,
    ST_ESC,
    ST_CSI,
    ST_OSC,
    ST_OSC_ESC,
    ST_STRING,
    ST_STRING_ESC,
    ST_CHARSET
};

static const uint8_t palette[16][3] = {
    { 16, 20, 24 },    /* 0 black (terminal background) */
    { 224, 108, 117 }, /* 1 red */
    { 152, 195, 121 }, /* 2 green */
    { 229, 192, 123 }, /* 3 yellow */
    { 97, 175, 239 },  /* 4 blue */
    { 198, 120, 221 }, /* 5 magenta */
    { 86, 182, 194 },  /* 6 cyan */
    { 207, 214, 222 }, /* 7 light grey */
    { 92, 99, 112 },   /* 8 dark grey */
    { 255, 123, 134 }, /* 9 bright red */
    { 181, 232, 144 }, /* 10 bright green */
    { 255, 214, 138 }, /* 11 bright yellow */
    { 130, 199, 255 }, /* 12 bright blue */
    { 226, 156, 245 }, /* 13 bright magenta */
    { 126, 224, 234 }, /* 14 bright cyan */
    { 255, 255, 255 }, /* 15 white */
};

static struct VtCell blank_cell(int attr)
{
    struct VtCell c;
    c.ch = ' ';
    /* Keep the foreground nibble too: the cursor is drawn by swapping
     * foreground and background of the cell under it. */
    c.attr = (uint8_t)attr;
    return c;
}

static void blank_row(struct Vt *vt, int row)
{
    struct VtCell c = blank_cell(vt->attr);
    struct VtCell *p = vt->grid + (size_t)row * vt->cols;
    int i;

    for (i = 0; i < vt->cols; i++)
        p[i] = c;
}

static void clear_history(struct Vt *vt)
{
    vt->hist_count = 0;
    vt->hist_next = 0;
}

static void push_history(struct Vt *vt, const struct VtCell *row)
{
    struct VtCell *dst;

    if (vt->hist_cap <= 0 || !vt->hist)
        return;
    dst = vt->hist + (size_t)vt->hist_next * vt->cols;
    memcpy(dst, row, (size_t)vt->cols * sizeof(*dst));
    vt->hist_next = (vt->hist_next + 1) % vt->hist_cap;
    if (vt->hist_count < vt->hist_cap)
        vt->hist_count++;
}

static void clear_region(struct Vt *vt)
{
    int r;
    for (r = 0; r < vt->rows; r++)
        blank_row(vt, r);
    vt->top = 0;
    vt->bot = vt->rows - 1;
}

void vt_reset(struct Vt *vt)
{
    vt->cx = vt->cy = 0;
    vt->attr = 0x07;
    vt->wrap_pending = 0;
    vt->cursor_visible = 1;
    vt->top = 0;
    vt->bot = vt->rows - 1;
    vt->state = ST_NORMAL;
    vt->utf8_need = 0;
    clear_history(vt);
    clear_region(vt);
}

void vt_init(struct Vt *vt, int cols, int rows)
{
    memset(vt, 0, sizeof(*vt));
    if (cols < 1)
        cols = 1;
    if (cols > VT_MAX_COLS)
        cols = VT_MAX_COLS;
    if (rows < 1)
        rows = 1;
    if (rows > VT_MAX_ROWS)
        rows = VT_MAX_ROWS;
    vt->cols = cols;
    vt->rows = rows;
    vt->grid = calloc((size_t)cols * rows, sizeof(struct VtCell));
    vt->hist_cap = VT_HIST_LINES;
    vt->hist = calloc((size_t)vt->hist_cap * cols, sizeof(struct VtCell));
    if (!vt->hist) {
        vt->hist_cap = 0;
        vt->hist = NULL;
    }
    if (!vt->grid) {
        vt->cols = vt->rows = 0;
        return;
    }
    vt_reset(vt);
}

void vt_free(struct Vt *vt)
{
    free(vt->grid);
    free(vt->hist);
    memset(vt, 0, sizeof(*vt));
}

int vt_resize(struct Vt *vt, int cols, int rows)
{
    struct VtCell *ng;
    int r, shift = 0;

    if (cols < 1)
        cols = 1;
    if (cols > VT_MAX_COLS)
        cols = VT_MAX_COLS;
    if (rows < 1)
        rows = 1;
    if (rows > VT_MAX_ROWS)
        rows = VT_MAX_ROWS;

    if (cols != vt->cols) {
        struct VtCell *nh;

        ng = calloc((size_t)cols * rows, sizeof(*ng));
        if (!ng)
            return 0;
        free(vt->grid);
        vt->grid = ng;
        vt->cols = cols;
        vt->rows = rows;
        nh = calloc((size_t)VT_HIST_LINES * cols, sizeof(*nh));
        free(vt->hist);
        vt->hist = nh;
        vt->hist_cap = nh ? VT_HIST_LINES : 0;
        vt->hist_count = vt->hist_next = 0;
        vt->state = ST_NORMAL;
        vt->utf8_need = 0;
        vt_reset(vt);
        return 1;
    }

    if (rows == vt->rows)
        return 0;
    ng = calloc((size_t)cols * rows, sizeof(*ng));
    if (!ng)
        return 0;

    if (rows < vt->rows) {
        shift = vt->cy - (rows - 1);
        if (shift < 0)
            shift = 0;
        for (r = 0; r < shift; r++)
            push_history(vt, vt->grid + (size_t)r * cols);
        for (r = 0; r < rows; r++)
            memcpy(ng + (size_t)r * cols,
                   vt->grid + (size_t)(r + shift) * cols,
                   (size_t)cols * sizeof(*ng));
        vt->cy -= shift;
        if (vt->cy < 0)
            vt->cy = 0;
    } else {
        memcpy(ng, vt->grid, (size_t)cols * vt->rows * sizeof(*ng));
        for (r = vt->rows; r < rows; r++) {
            struct VtCell c = blank_cell(vt->attr);
            int x;
            for (x = 0; x < cols; x++)
                ng[(size_t)r * cols + x] = c;
        }
    }
    free(vt->grid);
    vt->grid = ng;
    vt->rows = rows;
    vt->top = 0;
    vt->bot = rows - 1;
    if (vt->cy >= rows)
        vt->cy = rows - 1;
    if (vt->cx >= cols)
        vt->cx = cols - 1;
    vt->wrap_pending = 0;
    return 0;
}

static void scroll_up(struct Vt *vt, int n)
{
    struct VtCell *tmp;
    int top = vt->top, bot = vt->bot;
    int full = (top == 0 && bot == vt->rows - 1);

    if (top > bot || n <= 0)
        return;
    if (n > bot - top + 1)
        n = bot - top + 1;
    if (full) {
        int i;
        for (i = 0; i < n; i++)
            push_history(vt, vt->grid + (size_t)i * vt->cols);
    }
    tmp = malloc((size_t)(bot - top + 1) * vt->cols * sizeof(*tmp));
    if (!tmp) {
        int r;
        for (r = top; r <= bot; r++)
            blank_row(vt, r);
        return;
    }
    memcpy(tmp, vt->grid + (size_t)(top + n) * vt->cols,
           (size_t)(bot - top + 1 - n) * vt->cols * sizeof(*tmp));
    memcpy(vt->grid + (size_t)top * vt->cols, tmp,
           (size_t)(bot - top + 1 - n) * vt->cols * sizeof(*tmp));
    {
        int r;
        struct VtCell c = blank_cell(vt->attr);
        for (r = bot - n + 1; r <= bot; r++) {
            struct VtCell *p = vt->grid + (size_t)r * vt->cols;
            int x;
            for (x = 0; x < vt->cols; x++)
                p[x] = c;
        }
    }
    free(tmp);
}

static void scroll_down(struct Vt *vt, int n)
{
    struct VtCell *tmp;
    int top = vt->top, bot = vt->bot;

    if (top > bot || n <= 0)
        return;
    if (n > bot - top + 1)
        n = bot - top + 1;
    tmp = malloc((size_t)(bot - top + 1) * vt->cols * sizeof(*tmp));
    if (!tmp)
        return;
    memcpy(tmp, vt->grid + (size_t)top * vt->cols,
           (size_t)(bot - top + 1 - n) * vt->cols * sizeof(*tmp));
    memcpy(vt->grid + (size_t)(top + n) * vt->cols, tmp,
           (size_t)(bot - top + 1 - n) * vt->cols * sizeof(*tmp));
    {
        int r;
        struct VtCell c = blank_cell(vt->attr);
        for (r = top; r < top + n; r++) {
            struct VtCell *p = vt->grid + (size_t)r * vt->cols;
            int x;
            for (x = 0; x < vt->cols; x++)
                p[x] = c;
        }
    }
    free(tmp);
}

static void linefeed(struct Vt *vt)
{
    if (vt->cy == vt->bot)
        scroll_up(vt, 1);
    else if (vt->cy < vt->rows - 1)
        vt->cy++;
    vt->wrap_pending = 0;
}

static void reverse_index(struct Vt *vt)
{
    if (vt->cy == vt->top)
        scroll_down(vt, 1);
    else if (vt->cy > 0)
        vt->cy--;
    vt->wrap_pending = 0;
}

static void put_cell(struct Vt *vt, uint8_t ch)
{
    struct VtCell *p;

    if (vt->cols <= 0 || vt->rows <= 0)
        return;
    if (vt->wrap_pending) {
        vt->cx = 0;
        linefeed(vt);
        vt->wrap_pending = 0;
    }
    if (vt->cx < 0)
        vt->cx = 0;
    if (vt->cx >= vt->cols)
        vt->cx = vt->cols - 1;
    if (vt->cy < 0)
        vt->cy = 0;
    if (vt->cy >= vt->rows)
        vt->cy = vt->rows - 1;
    p = vt->grid + (size_t)vt->cy * vt->cols + vt->cx;
    p->ch = ch;
    p->attr = (uint8_t)vt->attr;
    if (vt->cx == vt->cols - 1)
        vt->wrap_pending = 1;
    else
        vt->cx++;
}

static int csi_arg(const struct Vt *vt, int idx, int def)
{
    int v;
    if (idx >= vt->csi_n)
        return def;
    v = vt->csi_vals[idx];
    return v <= 0 ? def : v;
}

static void erase_cells(struct Vt *vt, int row, int from, int to)
{
    int x;
    struct VtCell c = blank_cell(vt->attr);

    if (row < 0 || row >= vt->rows)
        return;
    if (from < 0)
        from = 0;
    if (to > vt->cols)
        to = vt->cols;
    for (x = from; x < to; x++)
        vt->grid[(size_t)row * vt->cols + x] = c;
}

static int color_to_ansi(int r, int g, int b)
{
    return (r >= 128 ? 1 : 0) | (g >= 128 ? 2 : 0) | (b >= 128 ? 4 : 0);
}

static int color256_to_ansi(int n)
{
    static const int lv[6] = { 0, 95, 135, 175, 215, 255 };
    int i, best = 0, bestd = 1 << 30;
    int r, g, b;

    if (n < 16)
        return n;
    if (n >= 232) {
        int v = 8 + (n - 232) * 10;
        return color_to_ansi(v, v, v);
    }
    n -= 16;
    r = lv[(n / 36) % 6];
    g = lv[(n / 6) % 6];
    b = lv[n % 6];
    for (i = 0; i < 8; i++) {
        int tr = (palette[i][0] - r);
        int tg = (palette[i][1] - g);
        int tb = (palette[i][2] - b);
        int d = tr * tr + tg * tg + tb * tb;
        if (d < bestd) {
            bestd = d;
            best = i;
        }
    }
    return best;
}

static void apply_sgr(struct Vt *vt)
{
    int fg = vt->attr & 0x0f, bg = (vt->attr >> 4) & 0x0f;
    int n = vt->csi_n;
    int i;

    if (n == 0) {
        fg = 7;
        bg = 0;
    }
    for (i = 0; i < n; i++) {
        int v = vt->csi_vals[i];
        switch (v) {
        case 0: fg = 7; bg = 0; break;
        case 1: if (fg < 8) fg += 8; break;
        case 2: case 3: case 4: case 5: case 9: break;
        case 7: { int t = fg; fg = bg; bg = t; break; }
        case 22: if (fg >= 8) fg -= 8; break;
        case 23: case 24: case 25: case 27: case 29: break;
        case 30: case 31: case 32: case 33:
        case 34: case 35: case 36: case 37: fg = v - 30; break;
        case 39: fg = 7; break;
        case 40: case 41: case 42: case 43:
        case 44: case 45: case 46: case 47: bg = v - 40; break;
        case 49: bg = 0; break;
        case 90: case 91: case 92: case 93:
        case 94: case 95: case 96: case 97: fg = v - 90 + 8; break;
        case 100: case 101: case 102: case 103:
        case 104: case 105: case 106: case 107: bg = v - 100 + 8; break;
        case 38: case 48: {
            int isfg = (v == 38);
            if (i + 1 < n && vt->csi_vals[i + 1] == 5 && i + 2 < n) {
                int c = color256_to_ansi(vt->csi_vals[i + 2]) & 7;
                if (isfg) fg = c; else bg = c;
                i += 2;
            } else if (i + 1 < n && vt->csi_vals[i + 1] == 2 && i + 4 < n) {
                int c = color_to_ansi(vt->csi_vals[i + 2],
                                      vt->csi_vals[i + 3],
                                      vt->csi_vals[i + 4]);
                if (isfg) fg = c; else bg = c;
                i += 4;
            } else {
                i = n; /* malformed: ignore the rest */
            }
            break;
        }
        default:
            break;
        }
    }
    vt->attr = (bg << 4) | fg;
}

static void csi_dispatch(struct Vt *vt, int final)
{
    int n, i, x, y;

    if (vt->csi_priv == '?') {
        if (final == 'h' || final == 'l') {
            for (i = 0; i < vt->csi_n; i++) {
                if (vt->csi_vals[i] == 25)
                    vt->cursor_visible = (final == 'h');
            }
        }
        /* Alternate screen, cursor keys, bracketed paste etc. are ignored. */
        return;
    }
    if (vt->csi_priv)
        return;

    n = csi_arg(vt, 0, 1);
    switch (final) {
    case 'A': vt->cy -= n; vt->wrap_pending = 0; break;
    case 'B': vt->cy += n; vt->wrap_pending = 0; break;
    case 'C': vt->cx += n; vt->wrap_pending = 0; break;
    case 'D': vt->cx -= n; vt->wrap_pending = 0; break;
    case 'E': vt->cy += n; vt->cx = 0; vt->wrap_pending = 0; break;
    case 'F': vt->cy -= n; vt->cx = 0; vt->wrap_pending = 0; break;
    case 'G': vt->cx = n - 1; vt->wrap_pending = 0; break;
    case 'd': vt->cy = n - 1; vt->wrap_pending = 0; break;
    case 'H': case 'f':
        y = csi_arg(vt, 0, 1) - 1;
        x = csi_arg(vt, 1, 1) - 1;
        vt->cx = x;
        vt->cy = y;
        vt->wrap_pending = 0;
        break;
    case 'J': {
        int mode = vt->csi_n ? vt->csi_vals[0] : 0;
        if (mode == 0) {
            erase_cells(vt, vt->cy, vt->cx, vt->cols);
            for (i = vt->cy + 1; i < vt->rows; i++)
                erase_cells(vt, i, 0, vt->cols);
        } else if (mode == 1) {
            for (i = 0; i < vt->cy; i++)
                erase_cells(vt, i, 0, vt->cols);
            erase_cells(vt, vt->cy, 0, vt->cx + 1);
        } else {
            for (i = 0; i < vt->rows; i++)
                erase_cells(vt, i, 0, vt->cols);
        }
        vt->wrap_pending = 0;
        break;
    }
    case 'K': {
        int mode = vt->csi_n ? vt->csi_vals[0] : 0;
        if (mode == 0)
            erase_cells(vt, vt->cy, vt->cx, vt->cols);
        else if (mode == 1)
            erase_cells(vt, vt->cy, 0, vt->cx + 1);
        else
            erase_cells(vt, vt->cy, 0, vt->cols);
        break;
    }
    case 'L':
        if (vt->cy >= vt->top && vt->cy <= vt->bot) {
            int save_top = vt->top, save_bot = vt->bot;
            vt->top = vt->cy;
            scroll_down(vt, n);
            vt->top = save_top;
            vt->bot = save_bot;
        }
        break;
    case 'M':
        if (vt->cy >= vt->top && vt->cy <= vt->bot) {
            int save_top = vt->top, save_bot = vt->bot;
            vt->top = vt->cy;
            scroll_up(vt, n);
            vt->top = save_top;
            vt->bot = save_bot;
        }
        break;
    case 'P': {
        struct VtCell *p;
        int cnt = n;
        if (vt->cx < 0 || vt->cy < 0 || vt->cy >= vt->rows)
            break;
        if (cnt > vt->cols - vt->cx)
            cnt = vt->cols - vt->cx;
        p = vt->grid + (size_t)vt->cy * vt->cols + vt->cx;
        memmove(p, p + cnt, (size_t)(vt->cols - vt->cx - cnt) * sizeof(*p));
        erase_cells(vt, vt->cy, vt->cols - cnt, vt->cols);
        break;
    }
    case '@': {
        struct VtCell *p;
        int cnt = n;
        if (vt->cx < 0 || vt->cy < 0 || vt->cy >= vt->rows)
            break;
        if (cnt > vt->cols - vt->cx)
            cnt = vt->cols - vt->cx;
        p = vt->grid + (size_t)vt->cy * vt->cols + vt->cx;
        memmove(p + cnt, p, (size_t)(vt->cols - vt->cx - cnt) * sizeof(*p));
        erase_cells(vt, vt->cy, vt->cx, vt->cx + cnt);
        break;
    }
    case 'X':
        erase_cells(vt, vt->cy, vt->cx, vt->cx + n);
        break;
    case 'S':
        scroll_up(vt, n);
        break;
    case 'T':
        scroll_down(vt, n);
        break;
    case 'r': {
        int t = csi_arg(vt, 0, 1) - 1;
        int b = csi_arg(vt, 1, vt->rows) - 1;
        if (t < 0) t = 0;
        if (b >= vt->rows) b = vt->rows - 1;
        if (t < b) {
            vt->top = t;
            vt->bot = b;
            vt->cx = 0;
            vt->cy = 0;
            vt->wrap_pending = 0;
        }
        break;
    }
    case 's':
        vt->saved_x = vt->cx;
        vt->saved_y = vt->cy;
        vt->saved_attr = vt->attr;
        break;
    case 'u':
        vt->cx = vt->saved_x;
        vt->cy = vt->saved_y;
        vt->attr = vt->saved_attr;
        vt->wrap_pending = 0;
        break;
    case 'm':
        apply_sgr(vt);
        break;
    default:
        break;
    }

    /* clamp cursor after movement */
    if (vt->cx < 0) vt->cx = 0;
    if (vt->cx >= vt->cols) vt->cx = vt->cols - 1;
    if (vt->cy < 0) vt->cy = 0;
    if (vt->cy >= vt->rows) vt->cy = vt->rows - 1;

    (void)i;
}

static void escape_dispatch(struct Vt *vt, unsigned char c)
{
    switch (c) {
    case '7':
        vt->saved_x = vt->cx;
        vt->saved_y = vt->cy;
        vt->saved_attr = vt->attr;
        break;
    case '8':
        vt->cx = vt->saved_x;
        vt->cy = vt->saved_y;
        vt->attr = vt->saved_attr;
        break;
    case 'D':
        linefeed(vt);
        break;
    case 'E':
        vt->cx = 0;
        linefeed(vt);
        break;
    case 'M':
        reverse_index(vt);
        break;
    case 'c':
        vt_reset(vt);
        break;
    default:
        break;
    }
}

static void csi_start(struct Vt *vt)
{
    vt->state = ST_CSI;
    vt->csi_n = 0;
    vt->csi_priv = 0;
    vt->csi_param_seen = 0;
    memset(vt->csi_vals, 0, sizeof(vt->csi_vals));
}

static void csi_param_byte(struct Vt *vt, unsigned char c)
{
    if (c >= '0' && c <= '9') {
        int idx = vt->csi_n > 0 ? vt->csi_n - 1 : 0;
        if (vt->csi_n == 0) {
            vt->csi_n = 1;
            vt->csi_vals[0] = 0;
        }
        if (idx < 16) {
            int v = vt->csi_vals[idx] * 10 + (c - '0');
            vt->csi_vals[idx] = v > 99999 ? 99999 : v;
        }
        vt->csi_param_seen = 1;
    } else if (c == ';' || c == ':') {
        if (vt->csi_n == 0)
            vt->csi_n = 1;
        if (vt->csi_n < 16) {
            vt->csi_vals[vt->csi_n] = 0;
            vt->csi_n++;
        }
        vt->csi_param_seen = 1;
    } else if (c == '?' || c == '>' || c == '=' || c == '<') {
        if (vt->csi_n == 0)
            vt->csi_priv = c;
        else
            vt->csi_priv = c;
    }
    /* other parameter bytes (0x20..0x2f) are ignored */
}

void vt_feed(struct Vt *vt, const unsigned char *buf, size_t len)
{
    size_t i;

    if (!vt->cols || !vt->rows || !vt->grid)
        return;
    for (i = 0; i < len; i++) {
        unsigned char c = buf[i];

        if (vt->utf8_need) {
            if ((c & 0xc0) == 0x80) {
                vt->utf8_cp = (vt->utf8_cp << 6) | (c & 0x3f);
                vt->utf8_need--;
                if (vt->utf8_need == 0) {
                    if (vt->utf8_cp < 0x20 || vt->utf8_cp == 0x7f)
                        continue;
                    put_cell(vt, '?');
                }
                continue;
            }
            vt->utf8_need = 0;
            put_cell(vt, '?');
            /* fall through to process this byte normally */
        }

        switch (vt->state) {
        case ST_NORMAL:
            if (c == 0x1b) {
                vt->state = ST_ESC;
            } else if (c == '\r') {
                vt->cx = 0;
                vt->wrap_pending = 0;
            } else if (c == '\n' || c == '\v' || c == '\f') {
                linefeed(vt);
            } else if (c == '\b') {
                if (vt->cx > 0)
                    vt->cx--;
                vt->wrap_pending = 0;
            } else if (c == '\t') {
                vt->cx = ((vt->cx / 8) + 1) * 8;
                if (vt->cx >= vt->cols)
                    vt->cx = vt->cols - 1;
                vt->wrap_pending = 0;
            } else if (c == 0x07 || c == 0x00 || c == 0x0e || c == 0x0f) {
                /* bell / NUL / shift-in / shift-out: ignore */
            } else if (c < 0x20 || c == 0x7f) {
                /* other C0 controls: ignore */
            } else if (c < 0x80) {
                put_cell(vt, c);
            } else if ((c & 0xe0) == 0xc0) {
                vt->utf8_cp = c & 0x1f;
                vt->utf8_need = 1;
            } else if ((c & 0xf0) == 0xe0) {
                vt->utf8_cp = c & 0x0f;
                vt->utf8_need = 2;
            } else if ((c & 0xf8) == 0xf0) {
                vt->utf8_cp = c & 0x07;
                vt->utf8_need = 3;
            } else {
                put_cell(vt, '?');
            }
            break;
        case ST_ESC:
            if (c == '[') {
                csi_start(vt);
            } else if (c == ']') {
                vt->state = ST_OSC;
            } else if (c == 'P' || c == '^' || c == '_') {
                vt->state = ST_STRING;
            } else if (c == '(' || c == ')' || c == '*' || c == '+') {
                vt->state = ST_CHARSET;
            } else {
                escape_dispatch(vt, c);
                vt->state = ST_NORMAL;
            }
            break;
        case ST_CSI:
            if (c >= 0x40 && c <= 0x7e) {
                csi_dispatch(vt, c);
                vt->state = ST_NORMAL;
            } else if (c >= 0x20 && c <= 0x3f) {
                csi_param_byte(vt, c);
            } else if (c == 0x1b) {
                vt->state = ST_ESC;
            } else if (c == 0x18 || c == 0x1a) {
                vt->state = ST_NORMAL;
            }
            /* other control bytes inside CSI are ignored */
            break;
        case ST_OSC:
            if (c == 0x07) {
                vt->state = ST_NORMAL;
            } else if (c == 0x1b) {
                vt->state = ST_OSC_ESC;
            }
            break;
        case ST_OSC_ESC:
            if (c == '\\') {
                vt->state = ST_NORMAL;
            } else if (c == 0x1b) {
                /* stay */
            } else {
                vt->state = ST_OSC;
            }
            break;
        case ST_STRING:
            if (c == 0x1b)
                vt->state = ST_STRING_ESC;
            break;
        case ST_STRING_ESC:
            if (c == '\\')
                vt->state = ST_NORMAL;
            else if (c != 0x1b)
                vt->state = ST_STRING;
            break;
        case ST_CHARSET:
            vt->state = ST_NORMAL;
            break;
        default:
            vt->state = ST_NORMAL;
            break;
        }
    }
}

int vt_max_scroll(const struct Vt *vt)
{
    return vt->hist_count;
}

static const struct VtCell *view_row(const struct Vt *vt, int hist_view, int r)
{
    static const struct VtCell blank = { ' ', 0x07 };

    if (r < hist_view) {
        int idx = vt->hist_count - hist_view + r;
        int slot;
        if (idx < 0 || idx >= vt->hist_count || vt->hist_cap <= 0)
            return &blank;
        slot = (vt->hist_next - vt->hist_count + idx) % vt->hist_cap;
        if (slot < 0)
            slot += vt->hist_cap;
        return vt->hist + (size_t)slot * vt->cols;
    }
    r -= hist_view;
    if (r < 0 || r >= vt->rows)
        return &blank;
    return vt->grid + (size_t)r * vt->cols;
}

void vt_render(struct Vt *vt, struct Gfx *g, int x, int y, int font_scale,
               int hist_view, int focused)
{
    int r, c, cw = 8 * font_scale, chh = 16 * font_scale;
    uint32_t bg_col = gfx_rgb(g, palette[0][0], palette[0][1], palette[0][2]);

    gfx_fill(g, x, y, vt->cols * cw, vt->rows * chh, bg_col);
    if (hist_view < 0)
        hist_view = 0;
    if (hist_view > vt->hist_count)
        hist_view = vt->hist_count;
    for (r = 0; r < vt->rows; r++) {
        const struct VtCell *row = view_row(vt, hist_view, r);
        for (c = 0; c < vt->cols; c++) {
            int fg = row[c].attr & 0x0f;
            int bg = (row[c].attr >> 4) & 0x0f;
            unsigned char ch = row[c].ch;
            int is_cursor = focused && hist_view == 0 && vt->cursor_visible &&
                            r == vt->cy && c == vt->cx;
            int px = x + c * cw, py = y + r * chh;
            uint32_t fgc, bgc;

            if (is_cursor) {
                int t = fg;
                fg = bg;
                bg = t;
                if (fg == bg)
                    fg = 7;
            }
            fgc = gfx_rgb(g, palette[fg][0], palette[fg][1], palette[fg][2]);
            bgc = gfx_rgb(g, palette[bg][0], palette[bg][1], palette[bg][2]);
            if (bg != 0)
                gfx_fill(g, px, py, cw, chh, bgc);
            if (ch < 0x20 || ch > 0x7e) {
                if (is_cursor)
                    gfx_fill(g, px, py, cw, chh, bgc);
                continue;
            }
            if (is_cursor)
                gfx_fill(g, px, py, cw, chh, bgc);
            gfx_text(g, px, py, (const char[]){(char)ch, 0}, font_scale, fgc);
        }
    }
}
