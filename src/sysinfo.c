#define _GNU_SOURCE
#include "sysinfo.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

static int read_int(const char *path, int *out)
{
    char buf[64];
    int fd;
    ssize_t n;
    char *end;
    long v;

    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return -1;
    buf[n] = 0;
    errno = 0;
    v = strtol(buf, &end, 10);
    if (errno || end == buf)
        return -1;
    *out = (int)v;
    return 0;
}

static int read_str(const char *path, char *out, size_t n)
{
    int fd;
    ssize_t r;

    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    r = read(fd, out, n - 1);
    close(fd);
    if (r <= 0)
        return -1;
    out[r] = 0;
    while (r > 0 && (out[r - 1] == '\n' || out[r - 1] == '\r' ||
                     out[r - 1] == ' '))
        out[--r] = 0;
    return 0;
}

static int write_str(const char *path, const char *s)
{
    int fd;
    ssize_t n;
    size_t len = strlen(s);

    fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    n = write(fd, s, len);
    close(fd);
    return n == (ssize_t)len ? 0 : -1;
}

/*
 * Brightness lives in one of two places:
 *   /sys/class/backlight/<name>/brightness   (standard backlight class)
 *   /sys/class/leds/<name>/brightness        (many Android vendor kernels;
 *                                             Kirin 710 uses lcd_backlight0,
 *                                             MTK uses lcd-backlight)
 * Prefer the standard class, then names that obviously mean LCD backlight.
 */
static int led_name_score(const char *name)
{
    if (strstr(name, "lcd_backlight") || strstr(name, "lcd-backlight"))
        return 100;
    if (strstr(name, "backlight"))
        return 80;
    if (strstr(name, "lcd_bl") || strstr(name, "lcd-bl"))
        return 70;
    if (strstr(name, "lcd") && strstr(name, "bl"))
        return 50;
    return 0;
}

static int init_brightness(struct BrightnessInfo *br)
{
    glob_t g;
    char candidate[400] = "";
    int best = 0;
    size_t i;

    memset(br, 0, sizeof(*br));
    if (glob("/sys/class/backlight/*", 0, NULL, &g) == 0) {
        for (i = 0; i < g.gl_pathc; i++) {
            char p[512];
            snprintf(p, sizeof(p), "%s/brightness", g.gl_pathv[i]);
            if (access(p, R_OK | W_OK) == 0) {
                snprintf(candidate, sizeof(candidate), "%.*s",
                         (int)sizeof(candidate) - 1, p);
                break;
            }
        }
        globfree(&g);
    }
    if (!candidate[0] && glob("/sys/class/leds/*", 0, NULL, &g) == 0) {
        for (i = 0; i < g.gl_pathc; i++) {
            const char *name = strrchr(g.gl_pathv[i], '/');
            char p[512];
            int score;

            if (!name)
                continue;
            name++;
            score = led_name_score(name);
            if (score <= best)
                continue;
            snprintf(p, sizeof(p), "%s/brightness", g.gl_pathv[i]);
            if (access(p, R_OK | W_OK) != 0)
                continue;
            best = score;
            snprintf(candidate, sizeof(candidate), "%.*s",
                     (int)sizeof(candidate) - 1, p);
        }
        globfree(&g);
    }
    if (!candidate[0])
        return 0;

    {
        char p[512];
        int cur = -1, max = -1;

        if (read_int(candidate, &cur) != 0)
            return 0;
        snprintf(p, sizeof(p), "%.*s", (int)(strlen(candidate) - strlen("brightness")), candidate);
        strncat(p, "max_brightness", sizeof(p) - strlen(p) - 1);
        if (read_int(p, &max) != 0 || max <= 0)
            max = 255;
        if (cur < 0)
            cur = 0;
        if (cur > max)
            cur = max;
        snprintf(br->path, sizeof(br->path), "%.*s",
                 (int)sizeof(br->path) - 1, candidate);
        br->max = max;
        br->raw = cur;
        br->cur = (cur * 100 + max / 2) / max;
        br->available = 1;
        return 1;
    }
}

int sysinfo_set_brightness_raw(struct SysInfo *si, int raw)
{
    struct BrightnessInfo *br = &si->bright;
    char buf[32];

    if (!br->available)
        return -1;
    if (raw < 0)
        raw = 0;
    if (raw > br->max)
        raw = br->max;
    snprintf(buf, sizeof(buf), "%d\n", raw);
    if (write_str(br->path, buf) != 0)
        return -1;
    br->raw = raw;
    br->cur = br->max > 0 ? (raw * 100 + br->max / 2) / br->max : 0;
    return 0;
}

int sysinfo_set_brightness(struct SysInfo *si, int percent)
{
    struct BrightnessInfo *br = &si->bright;
    int raw;

    if (!br->available)
        return -1;
    if (percent < 0)
        percent = 0;
    if (percent > 100)
        percent = 100;
    raw = (percent * br->max + 50) / 100;
    if (percent > 0 && raw == 0)
        raw = 1;
    return sysinfo_set_brightness_raw(si, raw);
}

static int battery_capacity(const char *dir, int *percent)
{
    char p[256];
    int now, full;

    snprintf(p, sizeof(p), "%s/capacity", dir);
    if (read_int(p, &now) == 0 && now >= 0 && now <= 100) {
        *percent = now;
        return 0;
    }
    snprintf(p, sizeof(p), "%s/charge_now", dir);
    if (read_int(p, &now) == 0) {
        snprintf(p, sizeof(p), "%s/charge_full", dir);
        if (read_int(p, &full) == 0) {
            *percent = full > 0 ? now * 100 / full : 0;
            while (*percent > 100)
                *percent = 100;
            return 0;
        }
    }
    snprintf(p, sizeof(p), "%s/energy_now", dir);
    if (read_int(p, &now) == 0) {
        snprintf(p, sizeof(p), "%s/energy_full", dir);
        if (read_int(p, &full) == 0) {
            *percent = full > 0 ? now * 100 / full : 0;
            while (*percent > 100)
                *percent = 100;
            return 0;
        }
    }
    return -1;
}

static void refresh_battery_locked(struct BatteryInfo *bat)
{
    char p[256];
    int pct = -1;
    int present = 1;

    bat->present = 0;
    bat->percent = -1;
    bat->status[0] = 0;
    if (!bat->dir[0])
        return;
    snprintf(p, sizeof(p), "%s/present", bat->dir);
    if (read_int(p, &present) == 0 && present == 0)
        return;
    if (battery_capacity(bat->dir, &pct) != 0)
        return;
    if (pct < 0)
        pct = 0;
    if (pct > 100)
        pct = 100;
    bat->present = 1;
    bat->percent = pct;
    snprintf(p, sizeof(p), "%s/status", bat->dir);
    if (read_str(p, bat->status, sizeof(bat->status)) != 0)
        snprintf(bat->status, sizeof(bat->status), "Unknown");
}

static void init_battery(struct BatteryInfo *bat)
{
    glob_t g;
    char first[192] = "";
    size_t i;

    memset(bat, 0, sizeof(*bat));
    bat->percent = -1;
    if (glob("/sys/class/power_supply/*", 0, NULL, &g) != 0)
        return;
    for (i = 0; i < g.gl_pathc; i++) {
        char p[256];
        int pct;

        if (battery_capacity(g.gl_pathv[i], &pct) != 0)
            continue;
        snprintf(p, sizeof(p), "%s/present", g.gl_pathv[i]);
        {
            int present = 1;
            if (read_int(p, &present) == 0 && present == 0)
                continue;
        }
        if (!first[0])
            snprintf(first, sizeof(first), "%s", g.gl_pathv[i]);
        if (strcmp(strrchr(g.gl_pathv[i], '/') + 1, "battery") == 0) {
            snprintf(first, sizeof(first), "%s", g.gl_pathv[i]);
            break;
        }
    }
    globfree(&g);
    if (first[0]) {
        snprintf(bat->dir, sizeof(bat->dir), "%s", first);
        refresh_battery_locked(bat);
    }
}

void sysinfo_refresh_battery(struct SysInfo *si)
{
    refresh_battery_locked(&si->bat);
}

static void default_route(char *out, size_t n)
{
    FILE *f;
    char line[256];

    out[0] = 0;
    f = fopen("/proc/net/route", "re");
    if (!f)
        return;
    if (!fgets(line, sizeof(line), f)) {
        fclose(f);
        return;
    }
    while (fgets(line, sizeof(line), f)) {
        char iface[16];
        unsigned long dest, gw, mask;
        unsigned flags;

        if (sscanf(line, "%15s %lx %lx %x %*d %*d %*d %lx", iface, &dest,
                   &gw, &flags, &mask) != 5)
            continue;
        if (dest == 0 && mask == 0 && (flags & 0x1)) {
            snprintf(out, n, "%s", iface);
            break;
        }
    }
    fclose(f);
}

static int if_score(const char *name, const char *def)
{
    int s = 1;

    if (def && def[0] && strcmp(name, def) == 0)
        s += 20;
    if (strncmp(name, "wlan", 4) == 0 || strncmp(name, "wl", 2) == 0)
        s += 6;
    else if (strncmp(name, "eth", 3) == 0 || strncmp(name, "en", 2) == 0)
        s += 4;
    else if (strncmp(name, "rmnet", 5) == 0 || strncmp(name, "ccmni", 5) == 0)
        s += 2;
    return s;
}

void sysinfo_refresh_net(struct SysInfo *si)
{
    struct if_nameindex *ifs, *it;
    struct ifreq ifr;
    char def[16];
    int sock, best = -1;
    int have = 0;
    char best_ip[16] = "", best_name[16] = "";

    si->has_ip = 0;
    si->ip[0] = 0;
    si->ifname[0] = 0;
    sock = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (sock < 0)
        return;
    default_route(def, sizeof(def));
    ifs = if_nameindex();
    if (!ifs) {
        close(sock);
        return;
    }
    for (it = ifs; it->if_index || it->if_name; it++) {
        struct sockaddr_in *sin;
        int score;

        if (!it->if_name || strcmp(it->if_name, "lo") == 0)
            continue;
        memset(&ifr, 0, sizeof(ifr));
        snprintf(ifr.ifr_name, sizeof(ifr.ifr_name), "%s", it->if_name);
        if (ioctl(sock, SIOCGIFFLAGS, &ifr) != 0)
            continue;
        if (!(ifr.ifr_flags & IFF_UP))
            continue;
        memset(&ifr, 0, sizeof(ifr));
        snprintf(ifr.ifr_name, sizeof(ifr.ifr_name), "%s", it->if_name);
        if (ioctl(sock, SIOCGIFADDR, &ifr) != 0)
            continue;
        sin = (struct sockaddr_in *)&ifr.ifr_addr;
        if (sin->sin_family != AF_INET)
            continue;
        {
            uint32_t a = ntohl(sin->sin_addr.s_addr);
            if ((a >> 24) == 127 || a == 0)
                continue;
        }
        score = if_score(it->if_name, def);
        if (score > best) {
            best = score;
            have = 1;
            inet_ntop(AF_INET, &sin->sin_addr, best_ip, sizeof(best_ip));
            snprintf(best_name, sizeof(best_name), "%s", it->if_name);
        }
    }
    if_freenameindex(ifs);
    close(sock);
    if (have) {
        si->has_ip = 1;
        snprintf(si->ip, sizeof(si->ip), "%s", best_ip);
        snprintf(si->ifname, sizeof(si->ifname), "%s", best_name);
    }
}

void sysinfo_init(struct SysInfo *si)
{
    memset(si, 0, sizeof(*si));
    init_brightness(&si->bright);
    /* Screen-off writes 0 to the backlight.  If the previous fbdesk was
     * killed while idle (or left it at 0), starting fresh must light the
     * panel again instead of drawing an invisible UI. */
    if (si->bright.available && si->bright.raw == 0)
        sysinfo_set_brightness(si, 60);
    init_battery(&si->bat);
    sysinfo_refresh_net(si);
}
