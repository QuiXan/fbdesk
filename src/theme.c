#include "theme.h"

#include <stddef.h>

struct Theme fb_theme = {
    { 18, 25, 34 },       /* bg */
    { 24, 33, 45 },       /* panel */
    { 10, 15, 22 },       /* bar */
    { 16, 23, 32 },       /* header */
    { 20, 28, 38 },       /* tab */
    { 48, 63, 82 },       /* border */
    { 34, 47, 62 },       /* line */
    { 40, 53, 68 },       /* control */
    { 34, 42, 53 },       /* control_dim */
    { 31, 45, 61 },       /* track */
    { 45, 59, 76 },       /* track_off */
    { 226, 234, 242 },    /* fg */
    { 238, 243, 248 },    /* bright */
    { 170, 183, 197 },    /* dim */
    { 56, 124, 235 },     /* accent */
    { 110, 175, 255 },    /* accent_hi */
    { 43, 55, 69 },       /* key */
    { 28, 38, 50 },       /* key_special */
    { 11, 15, 21 },       /* key_bg */
    { 16, 20, 24 },       /* term_bg */
    { 27, 36, 47 },       /* tab_inactive */
    { 95, 210, 150 },     /* ok */
    { 235, 190, 90 },     /* warn */
    { 235, 90, 95 },      /* danger */
    { 255, 255, 255 },    /* white */
    { 48, 160, 112 },     /* home_term */
    { 66, 122, 208 },     /* home_setting */
    { 208, 138, 60 },     /* home_calib */
};

struct AccentPreset {
    struct ThemeColor base;
    struct ThemeColor hi;
};

static const struct AccentPreset accent_presets[THEME_ACCENT_COUNT] = {
    { { 56, 124, 235 }, { 110, 175, 255 } },
    { { 40, 170, 110 }, { 110, 230, 170 } },
    { { 140, 90, 220 }, { 190, 155, 255 } },
    { { 210, 130, 40 }, { 245, 185, 95 } },
};

static const char *const accent_names[THEME_ACCENT_COUNT] = {
    "blue", "green", "violet", "amber",
};

uint32_t theme_col(struct Gfx *g, const struct ThemeColor *c)
{
    return gfx_rgb(g, c->r, c->g, c->b);
}

unsigned int theme_accent_rgb(void)
{
    return ((unsigned int)fb_theme.accent.r << 16) |
           ((unsigned int)fb_theme.accent.g << 8) |
           (unsigned int)fb_theme.accent.b;
}

int theme_accent_index(void)
{
    int i;
    for (i = 0; i < THEME_ACCENT_COUNT; i++) {
        if (fb_theme.accent.r == accent_presets[i].base.r &&
            fb_theme.accent.g == accent_presets[i].base.g &&
            fb_theme.accent.b == accent_presets[i].base.b)
            return i;
    }
    return -1;
}

const char *theme_accent_name(int idx)
{
    if (idx < 0 || idx >= THEME_ACCENT_COUNT)
        return "custom";
    return accent_names[idx];
}

void theme_set_accent_index(int idx)
{
    if (idx < 0 || idx >= THEME_ACCENT_COUNT)
        idx = 0;
    fb_theme.accent = accent_presets[idx].base;
    fb_theme.accent_hi = accent_presets[idx].hi;
}

void theme_set_accent_rgb(unsigned int rgb)
{
    fb_theme.accent.r = (unsigned char)((rgb >> 16) & 0xff);
    fb_theme.accent.g = (unsigned char)((rgb >> 8) & 0xff);
    fb_theme.accent.b = (unsigned char)(rgb & 0xff);
    fb_theme.accent_hi.r = (unsigned char)(fb_theme.accent.r +
                            (255 - fb_theme.accent.r) * 30 / 100);
    fb_theme.accent_hi.g = (unsigned char)(fb_theme.accent.g +
                            (255 - fb_theme.accent.g) * 30 / 100);
    fb_theme.accent_hi.b = (unsigned char)(fb_theme.accent.b +
                            (255 - fb_theme.accent.b) * 30 / 100);
}
