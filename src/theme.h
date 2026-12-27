#ifndef FBDESK_THEME_H
#define FBDESK_THEME_H

#include "gfx.h"

/* One palette entry is kept as RGB rather than a packed pixel value because
 * the framebuffer's pixel format is not known until runtime. */
struct ThemeColor {
    unsigned char r, g, b;
};

struct Theme {
    struct ThemeColor bg;          /* page background */
    struct ThemeColor panel;       /* cards and raised panels */
    struct ThemeColor bar;         /* status bar */
    struct ThemeColor header;      /* application title bar */
    struct ThemeColor tab;         /* terminal tab bar */
    struct ThemeColor border;      /* card border */
    struct ThemeColor line;        /* separators */
    struct ThemeColor control;     /* idle buttons */
    struct ThemeColor control_dim; /* disabled buttons */
    struct ThemeColor track;       /* slider track */
    struct ThemeColor track_off;   /* switch/track off */
    struct ThemeColor fg;          /* primary text */
    struct ThemeColor bright;      /* bright text / knob */
    struct ThemeColor dim;         /* secondary text */
    struct ThemeColor accent;
    struct ThemeColor accent_hi;
    struct ThemeColor key;         /* keyboard key */
    struct ThemeColor key_special; /* keyboard special key */
    struct ThemeColor key_bg;      /* keyboard background */
    struct ThemeColor term_bg;     /* terminal background */
    struct ThemeColor tab_inactive;
    struct ThemeColor ok;
    struct ThemeColor warn;
    struct ThemeColor danger;
    struct ThemeColor white;
    struct ThemeColor home_term;
    struct ThemeColor home_setting;
    struct ThemeColor home_calib;
};

enum ThemeAccent {
    THEME_ACCENT_BLUE = 0,
    THEME_ACCENT_GREEN,
    THEME_ACCENT_VIOLET,
    THEME_ACCENT_AMBER,
    THEME_ACCENT_COUNT
};

extern struct Theme fb_theme;

uint32_t theme_col(struct Gfx *g, const struct ThemeColor *c);
void theme_set_accent_index(int idx);
void theme_set_accent_rgb(unsigned int rgb);
int theme_accent_index(void);
unsigned int theme_accent_rgb(void);
const char *theme_accent_name(int idx);

#endif
