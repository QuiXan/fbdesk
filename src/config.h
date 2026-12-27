#ifndef FBDESK_CONFIG_H
#define FBDESK_CONFIG_H

#define BAR_HEIGHT_MIN 4
#define BAR_HEIGHT_MAX 10
#define BAR_HEIGHT_DEFAULT 7
#define STATUS_MARGIN_MIN 0
#define STATUS_MARGIN_MAX 15
#define STATUS_MARGIN_DEFAULT 0

struct TouchArea {
    int x, y, w, h;
};

struct FbdeskConfig {
    int has_area;
    struct TouchArea area;
    int has_brightness;
    int brightness;          /* raw backlight value */
    int has_timeout;
    int off_timeout;         /* seconds, 0 = never */
    int has_lock_screen;
    int lock_screen;         /* 1 = lock screen enabled */
    int has_double_tap_wake;
    int double_tap_wake;     /* 1 = double-tap wakes the screen */
    int has_bar_height;
    int bar_height;          /* percent of UI height, 4..10 */
    int has_status_margin_left;
    int status_margin_left;  /* percent of UI width added on the left */
    int has_status_margin_right;
    int status_margin_right; /* percent of UI width added on the right */
    int has_theme_accent;
    unsigned int theme_accent; /* 0xRRGGBB; presets or a custom colour */
    int has_wifi_backend;
    int wifi_backend;        /* 0=wpa_cli, 1=iwctl */
    int has_language;
    int language;            /* 0=English, 1=Simplified Chinese */
};

/* Load/save the first usable config file.  Currently stores touch_area,
 * brightness (raw) and off_timeout. */
int config_load(struct FbdeskConfig *cfg);
int config_save(const struct FbdeskConfig *cfg);

/* Load-modify-save one field while keeping the rest. */
int config_update_brightness(int raw);
int config_update_timeout(int seconds);
int config_update_lock_screen(int enabled);
int config_update_double_tap_wake(int enabled);
int config_update_bar_height(int percent);
int config_update_status_margins(int left, int right);
int config_update_theme_accent(unsigned int rgb);
int config_update_wifi_backend(int backend);
int config_update_language(int language);

/* Calibration helpers, implemented on top of the same file. */
int touch_area_load(struct TouchArea *a);
int touch_area_save(const struct TouchArea *a);
void touch_area_reset(void);

#endif
