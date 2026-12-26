#ifndef FBDESK_CONFIG_H
#define FBDESK_CONFIG_H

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
    int has_bar_width;
    int bar_width;           /* percent of UI width, 70..100 */
};

/* Load/save the first usable config file.  Currently stores touch_area,
 * brightness (raw) and off_timeout. */
int config_load(struct FbdeskConfig *cfg);
int config_save(const struct FbdeskConfig *cfg);

/* Load-modify-save one field while keeping the rest. */
int config_update_brightness(int raw);
int config_update_timeout(int seconds);
int config_update_lock_screen(int enabled);
int config_update_bar_width(int percent);

/* Calibration helpers, implemented on top of the same file. */
int touch_area_load(struct TouchArea *a);
int touch_area_save(const struct TouchArea *a);
void touch_area_reset(void);

#endif
