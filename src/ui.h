#ifndef FBDESK_UI_H
#define FBDESK_UI_H

#include <stddef.h>
#include <time.h>

#include "gfx.h"
#include "pty.h"
#include "sysinfo.h"
#include "vt.h"
#include "wifi.h"

#define TERM_MAX_TABS 5

enum UiScreen {
    SCR_HOME = 0,
    SCR_TERM,
    SCR_SETTINGS,
    SCR_LOCK
};

struct UiHwInfo {
    int fb_w, fb_h, fb_bpp;
    char fb_path[64];
    char fb_id[32];
    int touch_present;
    char touch_path[64];
    char touch_name[80];
    char touch_summary[128];
};

enum UiControl {
    CTL_NONE = 0,
    CTL_BACK,
    CTL_KBTOGGLE,
    CTL_KEY,
    CTL_ICON,
    CTL_BATTERY,
    CTL_BR_MINUS,
    CTL_BR_PLUS,
    CTL_SLIDER,
    CTL_TIMEOUT,
    CTL_LOCKSWITCH,
    CTL_DT2W_SWITCH,
    CTL_SCROLL,
    CTL_SCROLLBAR,
    CTL_LOCK,
    CTL_PWR_BTN,
    CTL_PWR_CANCEL,
    CTL_PWR_OK,
    CTL_PWR_OUTSIDE,
    CTL_BAR_MINUS,
    CTL_BAR_PLUS,
    CTL_BAR_SLIDER,
    CTL_TAB,
    CTL_TAB_CLOSE,
    CTL_TAB_ADD,
    CTL_TAB_CANCEL,
    CTL_TAB_OK,
    CTL_SET_DISPLAY,
    CTL_SET_SYSTEM,
    CTL_SET_LANGUAGE,
    CTL_MARGIN_SLIDER,
    CTL_MARGIN_L_MINUS,
    CTL_MARGIN_L_PLUS,
    CTL_MARGIN_R_MINUS,
    CTL_MARGIN_R_PLUS,
    CTL_THEME_MINUS,
    CTL_THEME_PLUS,
    CTL_SET_WIFI,
    CTL_WIFI_SWITCH,
    CTL_WIFI_BACKEND,
    CTL_WIFI_NET,
    CTL_WIFI_SCAN,
    CTL_WIFI_SCROLLBAR,
    CTL_WIFI_HIDDEN,
    CTL_WIFI_HIDDEN_SEC,
    CTL_WIFI_HIDDEN_CONNECT
};

struct KeyDef {
    const char *label;
    unsigned char code;
    unsigned char weight;    /* tenths, 10 = one ordinary key */
};

struct KeyRect {
    struct Rect r;
    const struct KeyDef *def;
};

struct TermTab {
    struct Vt vt;
    struct Shell sh;
    int started;
    int exit_shown;
    int error_shown;
    char error[160];
    int hist_view;
};

struct Ui {
    int w, h, u;

    int screen;
    int calib_requested;     /* main should exec the calibration mode */
    int persist;             /* save brightness/timeout changes to config */
    int power_menu;          /* 0 none, 1 power menu, 2/3 confirm reboot/off */
    int power_action;        /* 1 reboot, 2 power off; main executes it */
    int lockscreen_enabled;  /* 0 = skip lock screen on startup and idle */
    int double_tap_wake;     /* 1 = double-tap wakes the screen */
    int stop_android;        /* show/allow the exit action */
    int settings_page;       /* 0 root, 1 display, 2 system, 3 wifi */
    int status_margin_left;  /* percent added on the left of status content */
    int status_margin_right; /* percent added on the right of status content */
    int margin_drag_side;    /* 0 left, 1 right, selected by nearest handle */
    int wifi_backend;        /* effective backend, -1 when none/auto unresolved */
    int wifi_enabled;
    int wifi_connected;
    char wifi_ssid[WIFI_SSID_MAX];
    struct WifiNetwork wifi_networks[WIFI_MAX_NETWORKS];
    int wifi_count;
    int wifi_scan_error;
    int wifi_loading;
    int wifi_pass_mode;
    int wifi_selected_net;
    char wifi_password[64];
    int wifi_password_len;
    int wifi_hidden_mode;
    int wifi_hidden_secure;
    int wifi_hidden_focus;
    char wifi_hidden_ssid[64];
    int wifi_hidden_ssid_len;
    char wifi_hidden_password[64];
    int wifi_hidden_password_len;
    int wifi_scroll;
    int wifi_visible_rows;
    int wifi_scroll_max;
    int wifi_scroll_drag;
    int wifi_scroll_grab;
    int kb_visible;
    int kb_page;             /* 0 = letters, 1 = symbols */
    int shift, ctrl, alt;
    int active_ctl;
    int active_key;          /* index into key_rects */
    int slider_drag;
    int timeout_drag;
    int term_scroll_drag;
    int term_sb_drag;
    int term_sb_grab;
    int term_last_y;
    int term_scroll_accum;
    int lock_drag;
    int lock_grab_dx;        /* finger offset from the knob centre */
    int lock_progress;       /* 0..100, slide-right unlock progress */
    int lock_track_x, lock_track_y, lock_track_w, lock_track_h;
    int screen_off;          /* idle timeout turned the backlight off */
    int off_timeout;         /* seconds; 0 = never */
    int dimmed;              /* pre-off dim + lock screen active */
    int wake_tap_armed;      /* first of the two tap-to-wake touches ended */
    int wake_touch_active;   /* a touch started while the screen was off */
    int wake_start_x, wake_start_y;
    long long wake_tap_ms;
    long long wifi_net_press_ms;
    int saved_brightness;    /* brightness to restore on touch wake */
    int wake_brightness_pending; /* set by wake, applied after first frame */
    long long last_activity_ms;
    int cursor_on;           /* terminal cursor blink state */
    long long cursor_epoch_ms;

    /* layout cache, filled by ui_render() and read by touch handlers */
    int status_h, header_h, tab_h, key_h;
    int bar_height;          /* percent of UI height, 4..10 */
    struct Rect tab_bar_rect;
    struct Rect tab_rect[TERM_MAX_TABS];
    struct Rect tab_close_rect[TERM_MAX_TABS];
    struct Rect tab_add_rect;
    struct Rect tab_confirm_panel, tab_confirm_cancel, tab_confirm_ok;
    int tab_close_confirm;
    int tab_close_index;
    struct Rect icon_rect[3];
    struct Rect back_rect, kb_toggle_rect;
    struct KeyRect key_rects[80];
    int key_count;
    struct Rect br_minus_rect, br_plus_rect, slider_rect;
    struct Rect bar_minus_rect, bar_plus_rect, bar_slider_rect;
    int bar_slider_x0, bar_slider_x1;
    struct Rect margin_slider_rect;
    struct Rect margin_left_minus, margin_left_plus;
    struct Rect margin_right_minus, margin_right_plus;
    struct Rect theme_minus_rect, theme_plus_rect;
    int margin_slider_x0, margin_slider_x1;
    struct Rect timeout_rect;
    struct Rect batt_rect;
    struct Rect pwr_panel, pwr_btn[4], pwr_exit, pwr_cancel, pwr_ok;
    struct Rect lock_switch_rect, dt2w_switch_rect;
    struct Rect set_root_wifi, set_root_display, set_root_lock, set_root_system;
    struct Rect set_root_dt2w;
    struct Rect set_root_language;
    struct Rect wifi_switch_rect, wifi_page_switch_rect;
    struct Rect wifi_backend_rect[WIFI_BACKEND_COUNT];
    struct Rect wifi_hidden_rect;
    struct Rect wifi_hidden_ssid_rect, wifi_hidden_pass_rect;
    struct Rect wifi_hidden_sec_rect[2];
    struct Rect wifi_hidden_connect_rect;
    struct Rect wifi_net_rect[WIFI_MAX_NETWORKS];
    struct Rect wifi_scan_rect;
    struct Rect wifi_scrollbar_rect, wifi_scroll_thumb_rect;
    struct Rect set_card[5];  /* display: brightness, timeout, bar, margin, accent */
    int slider_x0, slider_x1;
    int timeout_x0, timeout_x1, timeout_y, timeout_h;
    int term_text_top, term_text_bottom;
    int term_x, term_y, term_fs, term_cols, term_rows;
    int term_sb_x, term_sb_y, term_sb_w, term_sb_h;

    /* terminal tabs */
    struct TermTab tabs[TERM_MAX_TABS];
    int tab_count;
    int active_tab;

    struct SysInfo sys;
    struct UiHwInfo hw;
    char clock[12];
    char date[32];
    time_t last_net_check;
    time_t last_bat_check;

    /* Dirty rectangle: only this area has to be redrawn/copied. */
    struct Rect dirty;
    int dirty_valid;
};

void ui_init(struct Ui *ui, int w, int h, const struct UiHwInfo *hw);
void ui_free(struct Ui *ui);
void ui_reinit_preserving_term(struct Ui *ui, int w, int h,
                               const struct UiHwInfo *hw);
void ui_set_bar_height(struct Ui *ui, int percent);
void ui_touch_down(struct Ui *ui, int x, int y);
void ui_touch_move(struct Ui *ui, int x, int y);
void ui_touch_up(struct Ui *ui, int x, int y);
/* Hardware power key: toggle screen off/on (also releases a blank panel). */
void ui_power_key(struct Ui *ui);
void ui_power_menu_open(struct Ui *ui);
void ui_long_press_tick(struct Ui *ui);
/* updates clock/network/battery state; returns 1 if the picture changed */
int ui_tick(struct Ui *ui, time_t now);
void ui_render(struct Ui *ui, struct Gfx *g);
/* Dirty-rectangle protocol: after events call ui_get_dirty(); set the Gfx
 * clip to that rectangle, call ui_render() and fbdev_present_rect(), then
 * ui_clear_dirty(). */
void ui_mark_dirty(struct Ui *ui, int x, int y, int w, int h);
void ui_mark_all(struct Ui *ui);
int ui_get_dirty(const struct Ui *ui, struct Rect *out);
void ui_clear_dirty(struct Ui *ui);
/* 1 while the terminal cursor should blink (so poll() can wake in time) */
int ui_cursor_blink_active(const struct Ui *ui);
/* pty event-loop hooks */
int ui_term_fd(const struct Ui *ui);
int ui_term_pump(struct Ui *ui);
int ui_term_fd_at(const struct Ui *ui, int idx);
int ui_term_pump_at(struct Ui *ui, int idx);

#endif
