#include "ui.h"
#include "build_config.h"
#include "theme.h"
#include "keyboard.h"

#include <string.h>

#include "ui_internal.h"
#if CONFIG_APP_KEYBOARD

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

static const struct KeyDef *kb_row(const struct Ui *ui, int r)
{
    const struct KeyDef (*rows)[KB_COLS];

    if (r == 0)
        return kb_nav;
    rows = ui->kb_page == 0 ? kb_alpha : kb_symbols;
    return rows[r - 1];
}

void keyboard_layout(struct Ui *ui)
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
    uint32_t bg = theme_col(g, &fb_theme.key_bg);
    uint32_t normal = theme_col(g, &fb_theme.key);
    uint32_t special = theme_col(g, &fb_theme.key_special);
    uint32_t accent = theme_col(g, &fb_theme.accent);
    uint32_t fg = theme_col(g, &fb_theme.bright);
    uint32_t fg_special = theme_col(g, &fb_theme.dim);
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

void keyboard_render(struct Ui *ui, struct Gfx *g)
{
    int top;

    if (!ui->kb_visible) {
        ui->key_count = 0;
        return;
    }
    top = ui->h - KB_ROWS * ui->key_h;
    if (gfx_intersects(g, 0, top, ui->w, KB_ROWS * ui->key_h)) {
        keyboard_layout(ui);
        draw_keyboard(ui, g);
    }
}

int keyboard_key_at(const struct Ui *ui, int x, int y)
{
    int i;

    for (i = 0; i < ui->key_count; i++) {
        if (rect_contains(&ui->key_rects[i].r, x, y))
            return i;
    }
    return -1;
}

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

static void emit(KeyboardSink sink, void *ctx, const char *s, size_t n)
{
    if (sink)
        sink(ctx, s, n);
}

int keyboard_press(struct Ui *ui, int idx, KeyboardSink sink, void *ctx)
{
    const struct KeyDef *d;
    char ch;

    if (idx < 0 || idx >= ui->key_count)
        return KB_RESULT_NONE;
    d = ui->key_rects[idx].def;
    switch (d->code) {
    case K_SHIFT:
        ui->shift = !ui->shift;
        return KB_RESULT_NONE;
    case K_CTRL:
        ui->ctrl = !ui->ctrl;
        return KB_RESULT_NONE;
    case K_ALT:
        ui->alt = !ui->alt;
        return KB_RESULT_NONE;
    case K_PAGE:
        ui->kb_page = ui->kb_page ? 0 : 1;
        ui->shift = 0;
        ui->active_key = -1;
        return KB_RESULT_NONE;
    default:
        break;
    }

    if (ui->alt)
        emit(sink, ctx, "\x1b", 1);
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
        emit(sink, ctx, &ch, 1);
        break;
    case K_BACKSPACE:
        emit(sink, ctx, "\x7f", 1);
        break;
    case K_ENTER:
        emit(sink, ctx, "\r", 1);
        break;
    case K_ESC:
        emit(sink, ctx, "\x1b", 1);
        break;
    case K_TAB:
        emit(sink, ctx, "\t", 1);
        break;
    case K_HOME:
        emit(sink, ctx, "\x1b[H", 3);
        break;
    case K_END:
        emit(sink, ctx, "\x1b[F", 3);
        break;
    case K_UP:
        emit(sink, ctx, "\x1b[A", 3);
        break;
    case K_DOWN:
        emit(sink, ctx, "\x1b[B", 3);
        break;
    case K_LEFT:
        emit(sink, ctx, "\x1b[D", 3);
        break;
    case K_RIGHT:
        emit(sink, ctx, "\x1b[C", 3);
        break;
    case K_F1:
        emit(sink, ctx, "\x1bOP", 3);
        break;
    case K_F2:
        emit(sink, ctx, "\x1bOQ", 3);
        break;
    case K_F3:
        emit(sink, ctx, "\x1bOR", 3);
        break;
    case K_F4:
        emit(sink, ctx, "\x1bOS", 3);
        break;
    case K_F5:
        emit(sink, ctx, "\x1b[15~", 5);
        break;
    case K_F6:
        emit(sink, ctx, "\x1b[17~", 5);
        break;
    case K_F7:
        emit(sink, ctx, "\x1b[18~", 5);
        break;
    case K_F8:
        emit(sink, ctx, "\x1b[19~", 5);
        break;
    case K_F9:
        emit(sink, ctx, "\x1b[20~", 5);
        break;
    case K_F10:
        emit(sink, ctx, "\x1b[21~", 5);
        break;
    case K_F11:
        emit(sink, ctx, "\x1b[23~", 5);
        break;
    case K_F12:
        emit(sink, ctx, "\x1b[24~", 5);
        break;
    default:
        break;
    }
    ui->shift = 0;
    ui->ctrl = 0;
    ui->alt = 0;
    return d->code == K_ENTER ? KB_RESULT_ENTER : KB_RESULT_INPUT;
}
#else /* !CONFIG_APP_KEYBOARD */

void keyboard_layout(struct Ui *ui) { ui->key_count = 0; }
void keyboard_render(struct Ui *ui, struct Gfx *g)
{
    (void)g;
    ui->key_count = 0;
}
int keyboard_key_at(const struct Ui *ui, int x, int y)
{
    (void)ui; (void)x; (void)y; return -1;
}
int keyboard_press(struct Ui *ui, int idx, KeyboardSink sink, void *ctx)
{
    (void)ui; (void)idx; (void)sink; (void)ctx;
    return KB_RESULT_NONE;
}

#endif /* CONFIG_APP_KEYBOARD */
