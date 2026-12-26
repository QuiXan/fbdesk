#ifndef FBDESK_SYSINFO_H
#define FBDESK_SYSINFO_H

#include <stddef.h>

struct BrightnessInfo {
    int available;
    int cur;                 /* 0..100 (derived from raw) */
    int raw;                 /* current raw value 0..max */
    int max;                 /* raw max_brightness */
    char path[256];          /* sysfs "brightness" file */
};

struct BatteryInfo {
    int present;
    int percent;             /* 0..100, -1 = unknown */
    char status[24];         /* Charging / Discharging / ... */
    char dir[192];           /* /sys/class/power_supply/<name> */
};

struct SysInfo {
    struct BrightnessInfo bright;
    struct BatteryInfo bat;
    char ip[16];
    char ifname[16];
    int has_ip;
};

void sysinfo_init(struct SysInfo *si);
void sysinfo_refresh_net(struct SysInfo *si);
void sysinfo_refresh_battery(struct SysInfo *si);
/* Returns 0 on success, -1 if no controllable backlight is available. */
int sysinfo_set_brightness(struct SysInfo *si, int percent);
int sysinfo_set_brightness_raw(struct SysInfo *si, int raw);

#endif
