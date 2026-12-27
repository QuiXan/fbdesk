#define _GNU_SOURCE
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* New paths we write to.  $HOME/.config/fbdesk.conf is preferred. */
static int config_paths(char paths[][256], int max)
{
    const char *env = getenv("FBDESK_CONFIG");
    const char *home = getenv("HOME");
    int n = 0;

    if (env && env[0]) {
        snprintf(paths[0], 256, "%s", env);
        return 1;
    }
    if (home && home[0] && n < max)
        snprintf(paths[n++], 256, "%s/.config/fbdesk.conf", home);
    if (geteuid() == 0 && n < max)
        snprintf(paths[n++], 256, "/root/.config/fbdesk.conf");
    if (n < max)
        snprintf(paths[n++], 256, "/data/local/tmp/fbdesk.conf");
    if (n < max)
        snprintf(paths[n++], 256, "/tmp/fbdesk.conf");
    return n;
}

/* Old locations, read once to migrate settings from older versions. */
static int legacy_paths(char paths[][256], int max)
{
    const char *home = getenv("HOME");
    int n = 0;

    if (home && home[0] && n < max)
        snprintf(paths[n++], 256, "%s/.fbdesk.conf", home);
    if (geteuid() == 0 && n < max)
        snprintf(paths[n++], 256, "/root/.fbdesk.conf");
    return n;
}

static void ensure_parent(const char *path)
{
    char dir[256];
    const char *slash = strrchr(path, '/');

    if (!slash || slash == path)
        return;
    snprintf(dir, sizeof(dir), "%.*s", (int)(slash - path), path);
    mkdir(dir, 0755);
}

static int load_file(const char *path, struct FbdeskConfig *cfg)
{
    char line[256];
    FILE *f = fopen(path, "re");
    int found = 0;

    if (!f)
        return 0;
    while (fgets(line, sizeof(line), f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t')
            p++;
        if (strncmp(p, "touch_area", 10) == 0) {
            struct TouchArea a;
            p += 10;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '=') p++;
            if (sscanf(p, "%d , %d , %d , %d",
                       &a.x, &a.y, &a.w, &a.h) == 4) {
                cfg->area = a;
                cfg->has_area = 1;
                found = 1;
            }
        } else if (strncmp(p, "brightness", 10) == 0) {
            int v;
            p += 10;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '=') p++;
            if (sscanf(p, "%d", &v) == 1) {
                cfg->brightness = v;
                cfg->has_brightness = 1;
                found = 1;
            }
        } else if (strncmp(p, "off_timeout", 11) == 0) {
            int v;
            p += 11;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '=') p++;
            if (sscanf(p, "%d", &v) == 1 && v >= 0) {
                cfg->off_timeout = v;
                cfg->has_timeout = 1;
                found = 1;
            }
        } else if (strncmp(p, "lock_screen", 11) == 0) {
            int v;
            p += 11;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '=') p++;
            if (sscanf(p, "%d", &v) == 1) {
                cfg->lock_screen = v != 0;
                cfg->has_lock_screen = 1;
                found = 1;
            }
        } else if (strncmp(p, "double_tap_wake", 15) == 0) {
            int v;
            p += 15;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '=') p++;
            if (sscanf(p, "%d", &v) == 1) {
                cfg->double_tap_wake = v != 0;
                cfg->has_double_tap_wake = 1;
                found = 1;
            }
        } else if (strncmp(p, "bar_height", 10) == 0) {
            int v;
            p += 10;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '=') p++;
            if (sscanf(p, "%d", &v) == 1) {
                if (v < BAR_HEIGHT_MIN) v = BAR_HEIGHT_MIN;
                if (v > BAR_HEIGHT_MAX) v = BAR_HEIGHT_MAX;
                cfg->bar_height = v;
                cfg->has_bar_height = 1;
                found = 1;
            }
        } else if (strncmp(p, "status_margin_left", 18) == 0) {
            int v;
            p += 18;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '=') p++;
            if (sscanf(p, "%d", &v) == 1) {
                if (v < STATUS_MARGIN_MIN) v = STATUS_MARGIN_MIN;
                if (v > STATUS_MARGIN_MAX) v = STATUS_MARGIN_MAX;
                cfg->status_margin_left = v;
                cfg->has_status_margin_left = 1;
                found = 1;
            }
        } else if (strncmp(p, "status_margin_right", 19) == 0) {
            int v;
            p += 19;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '=') p++;
            if (sscanf(p, "%d", &v) == 1) {
                if (v < STATUS_MARGIN_MIN) v = STATUS_MARGIN_MIN;
                if (v > STATUS_MARGIN_MAX) v = STATUS_MARGIN_MAX;
                cfg->status_margin_right = v;
                cfg->has_status_margin_right = 1;
                found = 1;
            }
        } else if (strncmp(p, "theme_accent", 12) == 0) {
            char *end = NULL;
            unsigned long v;
            p += 12;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '=') p++;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '#')
                v = strtoul(p + 1, &end, 16);
            else
                v = strtoul(p, &end, 0);
            if (end != p) {
                cfg->theme_accent = (unsigned int)(v & 0xffffffu);
                cfg->has_theme_accent = 1;
                found = 1;
            }
        } else if (strncmp(p, "wifi_backend", 12) == 0) {
            int v;
            p += 12;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '=') p++;
            if (sscanf(p, "%d", &v) == 1 && v >= 0 && v <= 1) {
                cfg->wifi_backend = v;
                cfg->has_wifi_backend = 1;
                found = 1;
            }
        } else if (strncmp(p, "language", 8) == 0) {
            int v;
            p += 8;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '=') p++;
            if (sscanf(p, "%d", &v) == 1) {
                cfg->language = v ? 1 : 0;
                cfg->has_language = 1;
                found = 1;
            }
        }
    }
    fclose(f);
    return found;
}

int config_load(struct FbdeskConfig *cfg)
{
    const char *env = getenv("FBDESK_CONFIG");
    char paths[6][256], old[4][256];
    int n, i;

    memset(cfg, 0, sizeof(*cfg));
    n = config_paths(paths, 6);
    for (i = 0; i < n; i++) {
        if (load_file(paths[i], cfg))
            return 1;
    }
    if (env && env[0])
        return 0;
    n = legacy_paths(old, 4);
    for (i = 0; i < n; i++) {
        if (load_file(old[i], cfg)) {
            /* Move the old settings to ~/.config and drop the old file. */
            if (config_save(cfg) == 0)
                unlink(old[i]);
            return 1;
        }
    }
    return 0;
}

int config_save(const struct FbdeskConfig *cfg)
{
    char paths[6][256];
    int n = config_paths(paths, 6), i;

    for (i = 0; i < n; i++) {
        FILE *f;
        ensure_parent(paths[i]);
        f = fopen(paths[i], "we");
        if (!f)
            continue;
        fprintf(f, "# fbdesk config\n");
        if (cfg->has_area)
            fprintf(f, "touch_area=%d,%d,%d,%d\n",
                    cfg->area.x, cfg->area.y, cfg->area.w, cfg->area.h);
        if (cfg->has_brightness)
            fprintf(f, "brightness=%d\n", cfg->brightness);
        if (cfg->has_timeout)
            fprintf(f, "off_timeout=%d\n", cfg->off_timeout);
        if (cfg->has_lock_screen)
            fprintf(f, "lock_screen=%d\n", cfg->lock_screen ? 1 : 0);
        if (cfg->has_double_tap_wake)
            fprintf(f, "double_tap_wake=%d\n",
                    cfg->double_tap_wake ? 1 : 0);
        if (cfg->has_bar_height)
            fprintf(f, "bar_height=%d\n", cfg->bar_height);
        if (cfg->has_status_margin_left)
            fprintf(f, "status_margin_left=%d\n", cfg->status_margin_left);
        if (cfg->has_status_margin_right)
            fprintf(f, "status_margin_right=%d\n", cfg->status_margin_right);
        if (cfg->has_theme_accent)
            fprintf(f, "theme_accent=0x%06x\n", cfg->theme_accent);
        if (cfg->has_wifi_backend)
            fprintf(f, "wifi_backend=%d\n", cfg->wifi_backend);
        if (cfg->has_language)
            fprintf(f, "language=%d\n", cfg->language ? 1 : 0);
        if (fclose(f) == 0)
            return 0;
    }
    return -1;
}

int config_update_brightness(int raw)
{
    struct FbdeskConfig c;
    config_load(&c);
    c.has_brightness = 1;
    c.brightness = raw;
    return config_save(&c);
}

int config_update_timeout(int seconds)
{
    struct FbdeskConfig c;
    config_load(&c);
    c.has_timeout = 1;
    c.off_timeout = seconds;
    return config_save(&c);
}

int config_update_lock_screen(int enabled)
{
    struct FbdeskConfig c;
    config_load(&c);
    c.has_lock_screen = 1;
    c.lock_screen = enabled ? 1 : 0;
    return config_save(&c);
}

int config_update_double_tap_wake(int enabled)
{
    struct FbdeskConfig c;
    config_load(&c);
    c.has_double_tap_wake = 1;
    c.double_tap_wake = enabled ? 1 : 0;
    return config_save(&c);
}

int config_update_bar_height(int percent)
{
    struct FbdeskConfig c;
    config_load(&c);
    if (percent < BAR_HEIGHT_MIN) percent = BAR_HEIGHT_MIN;
    if (percent > BAR_HEIGHT_MAX) percent = BAR_HEIGHT_MAX;
    c.has_bar_height = 1;
    c.bar_height = percent;
    return config_save(&c);
}

int config_update_status_margins(int left, int right)
{
    struct FbdeskConfig c;
    config_load(&c);
    if (left < STATUS_MARGIN_MIN) left = STATUS_MARGIN_MIN;
    if (left > STATUS_MARGIN_MAX) left = STATUS_MARGIN_MAX;
    if (right < STATUS_MARGIN_MIN) right = STATUS_MARGIN_MIN;
    if (right > STATUS_MARGIN_MAX) right = STATUS_MARGIN_MAX;
    c.has_status_margin_left = 1;
    c.status_margin_left = left;
    c.has_status_margin_right = 1;
    c.status_margin_right = right;
    return config_save(&c);
}

int config_update_theme_accent(unsigned int rgb)
{
    struct FbdeskConfig c;
    config_load(&c);
    c.has_theme_accent = 1;
    c.theme_accent = rgb & 0xffffffu;
    return config_save(&c);
}

int config_update_wifi_backend(int backend)
{
    struct FbdeskConfig c;
    if (backend < 0 || backend > 1)
        return -1;
    config_load(&c);
    c.has_wifi_backend = 1;
    c.wifi_backend = backend;
    return config_save(&c);
}

int config_update_language(int language)
{
    struct FbdeskConfig c;
    config_load(&c);
    c.has_language = 1;
    c.language = language ? 1 : 0;
    return config_save(&c);
}

int touch_area_load(struct TouchArea *a)
{
    struct FbdeskConfig c;
    if (!config_load(&c) || !c.has_area)
        return 0;
    *a = c.area;
    return 1;
}

int touch_area_save(const struct TouchArea *a)
{
    struct FbdeskConfig c;
    config_load(&c);
    c.has_area = 1;
    c.area = *a;
    return config_save(&c);
}

void touch_area_reset(void)
{
    struct FbdeskConfig c;
    config_load(&c);
    c.has_area = 0;
    config_save(&c);
}
