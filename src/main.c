#define _GNU_SOURCE
#include "calib.h"
#include "fbdev.h"
#include "input.h"
#include "sysinfo.h"
#include "theme.h"
#include "ui.h"
#include "lang.h"
#include "build_config.h"

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/reboot.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define FBDESK_VERSION "0.45"

static volatile sig_atomic_t g_stop;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int write_file(const char *path, const char *s)
{
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    ssize_t n;
    if (fd < 0)
        return -1;
    n = write(fd, s, strlen(s));
    close(fd);
    return n == (ssize_t)strlen(s) ? 0 : -1;
}


struct AndroidService {
    const char *name;
    int stopped;
};

/* Only SurfaceFlinger needs to be stopped on this platform; the HWC and
 * display HAL services can keep running and are not touched. */
static struct AndroidService android_services[] = {
    { "surfaceflinger", 0 },
    { NULL, 0 }
};

static int run_helper_capture(char *const argv[], char *out, size_t outsz)
{
    int p[2], status = 0;
    pid_t pid;
    char buf[256];
    size_t len = 0;

    if (pipe(p) != 0)
        return -1;
    pid = fork();
    if (pid < 0) {
        close(p[0]);
        close(p[1]);
        return -1;
    }
    if (pid == 0) {
        int dn = open("/dev/null", O_RDWR);
        close(p[0]);
        if (dn >= 0) {
            dup2(dn, STDIN_FILENO);
            dup2(dn, STDERR_FILENO);
            close(dn);
        }
        dup2(p[1], STDOUT_FILENO);
        close(p[1]);
        execv(argv[0], argv);
        _exit(127);
    }
    close(p[1]);
    if (out && outsz)
        out[0] = 0;
    for (;;) {
        ssize_t n = read(p[0], buf, sizeof(buf));
        if (n > 0) {
            if (out && outsz > 1 && len + 1 < outsz) {
                size_t room = outsz - 1 - len;
                size_t copy = (size_t)n < room ? (size_t)n : room;
                memcpy(out + len, buf, copy);
                len += copy;
            }
        } else if (n == 0) {
            break;
        } else if (errno != EINTR) {
            break;
        }
    }
    close(p[0]);
    if (out && outsz)
        out[len] = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static int android_service_running(const char *name)
{
    char prop[128], out[128];
    char *argv[] = { (char *)"/system/bin/getprop", prop, NULL };

    snprintf(prop, sizeof(prop), "init.svc.%s", name);
    if (run_helper_capture(argv, out, sizeof(out)) != 0)
        return -1;
    return strstr(out, "running") != NULL;
}

static int android_service_set(const char *name, int on)
{
    char *argv[] = {
        (char *)"/system/bin/setprop",
        (char *)(on ? "ctl.start" : "ctl.stop"),
        (char *)name,
        NULL
    };

    return run_helper_capture(argv, NULL, 0);
}

static void android_services_restore(void);

static int android_services_stop(void)
{
    int i, stopped = 0, had_running = 0;

    if (access("/system/bin/getprop", X_OK) != 0 ||
        access("/system/bin/setprop", X_OK) != 0)
        return -1;
    for (i = 0; android_services[i].name; i++) {
        const char *name = android_services[i].name;
        int running = android_service_running(name);
        int j;

        if (running < 0) {
            fprintf(stderr, "fbdesk: cannot query Android service %s\n",
                    name);
            continue;
        }
        if (!running)
            continue;
        had_running = 1;
        if (android_service_set(name, 0) != 0) {
            fprintf(stderr, "fbdesk: cannot stop Android service %s\n", name);
            continue;
        }
        android_services[i].stopped = 1;
        stopped = 1;
        for (j = 0; j < 40; j++) {
            if (android_service_running(name) != 1)
                break;
            usleep(50000);
        }
    }
    if (stopped)
        atexit(android_services_restore);
    if (had_running && !stopped)
        return -1;
    return 0;
}

static void android_services_restore(void)
{
    int i;

    for (i = 0; android_services[i].name; i++) {
        if (!android_services[i].stopped)
            continue;
        (void)android_service_set(android_services[i].name, 1);
        android_services[i].stopped = 0;
    }
}

/* Termux's su environment has PATH without /vendor/bin, which hides the
 * vendor wpa_cli even though the binary is present.  Always put Android's
 * standard directories in front when running on Android. */
static void ensure_android_path(void)
{
    static const char prefix[] =
        "/vendor/bin:/system/bin:/system/xbin:/product/bin:"
        "/system_ext/bin:/odm/bin:/apex/com.android.runtime/bin";
    const char *old = getenv("PATH");
    char *path;

    if (access("/system/bin", X_OK) != 0)
        return;
    path = malloc(sizeof(prefix) + (old ? strlen(old) : 0) + 2);
    if (!path)
        return;
    snprintf(path, sizeof(prefix) + (old ? strlen(old) : 0) + 2,
             "%s%s%s", prefix, (old && old[0]) ? ":" : "", old ? old : "");
    setenv("PATH", path, 1);
    free(path);
}

static void daemonize_process(void)
{
    pid_t pid = fork();
    int fd;

    if (pid < 0) {
        perror("fbdesk: fork");
        exit(1);
    }
    if (pid > 0)
        _exit(0);
    (void)setsid();
    fd = open("/dev/null", O_RDWR);
    if (fd >= 0) {
        dup2(fd, STDIN_FILENO);
        dup2(fd, STDOUT_FILENO);
        dup2(fd, STDERR_FILENO);
        if (fd > 2)
            close(fd);
    }
}

/* Re-exec ourselves, stripping mode flags that must not leak between the
 * desktop and calibration runs. */
static void exec_self(char **argv, int with_calibrate, int with_no_lock)
{
    int argc = 0, i, n = 0;
    char **na;

    while (argv[argc])
        argc++;
    na = calloc((size_t)argc + 4, sizeof(char *));
    if (!na)
        _exit(127);
    na[n++] = argv[0];
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--calibrate") == 0 ||
            strcmp(argv[i], "--reset-touch-area") == 0 ||
            strcmp(argv[i], "--no-lock") == 0)
            continue;
        na[n++] = argv[i];
    }
    if (with_calibrate)
        na[n++] = "--calibrate";
    if (with_no_lock)
        na[n++] = "--no-lock";
    na[n] = NULL;
    /* Exec the real file name when possible so the process still shows up
     * as "fbdesk" (killall fbdesk) instead of the basename "exe". */
    {
        char exe[512];
        ssize_t len = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
        if (len > 0) {
            const char *deleted = " (deleted)";
            size_t dl = strlen(deleted);
            exe[len] = 0;
            if ((size_t)len > dl &&
                strcmp(exe + len - dl, deleted) == 0)
                exe[len - dl] = 0;
            execv(exe, na);
        }
    }
    execv("/proc/self/exe", na);
    fprintf(stderr, "fbdesk: exec /proc/self/exe: %s\n", strerror(errno));
    _exit(127);
}

static void do_power_action(int action)
{
    sync();
    if (action == 1) {
        if (reboot(RB_AUTOBOOT) == 0)
            return;
    } else {
        if (reboot(RB_POWER_OFF) == 0)
            return;
    }
    if (action == 1) {
        execl("/system/bin/reboot", "reboot", (char *)NULL);
        execl("/sbin/reboot", "reboot", (char *)NULL);
        execl("/bin/reboot", "reboot", (char *)NULL);
    } else {
        execl("/system/bin/reboot", "reboot", "-p", (char *)NULL);
        execl("/sbin/reboot", "reboot", "-p", (char *)NULL);
        execl("/bin/reboot", "reboot", "-p", (char *)NULL);
        execl("/sbin/poweroff", "poweroff", (char *)NULL);
        execl("/bin/poweroff", "poweroff", (char *)NULL);
    }
    fprintf(stderr, "fbdesk: power action failed: %s\n", strerror(errno));
}

static void usage(FILE *f)
{
    fprintf(f,
"fbdesk " FBDESK_VERSION " - a small framebuffer desktop for Linux/Android\n"
"\n"
"Usage: fbdesk [options]\n"
"\n"
"  --fb PATH          framebuffer device (default: auto /dev/fb0, /dev/graphics/fb0)\n"
"  --touch PATH       evdev node (default: auto-scan /dev/input/event*)\n"
"  --swap             force X/Y swap for touch coordinates\n"
"  --no-swap          disable the automatic X/Y swap\n"
"  --flip-x           mirror touch X\n"
"  --flip-y           mirror touch Y\n"
"  --grab             EVIOCGRAB the touchscreen (exclusive access)\n"
"  --no-touch         start without touch input (display test only)\n"
"  --brightness N     set initial backlight brightness, 1..100\n"
"  --scan-input       dump every /dev/input/event* node and exit\n"
"  --debug-touch      log each mapped touch event and screen change to stderr\n"
"  --no-lock          skip the startup lock screen (start at the home screen)\n"
"  --calibrate        run the full-screen '+' touch-area calibration, then reload\n"
"  --reset-touch-area forget saved calibration and use the whole panel\n"
"  --no-wake-lock     do not hold /sys/power/wake_lock\n"
"  --mtk-fb-blank     use MTK private display poweroff (may break double-tap wake)\n"
"  --power-key PATH   power-button evdev (default: auto-scan KEY_POWER)\n"
"  --no-power-key     do not grab/handle the power button\n"
"  -h, --help         show this help\n"
"  -v, --version      show version\n"
"\n"
"Touch X/Y swap is chosen automatically from the aspect ratio of the\n"
"touchscreen's ABS range versus the framebuffer.  Flips cannot be guessed;\n"
"use --flip-x / --flip-y if the pointer is mirrored.\n"
"In the terminal, swipe up/down in the text area to browse scrollback.\n");
}

int main(int argc, char **argv)
{
    const char *fb_path = NULL, *touch_path = NULL, *power_key_path = NULL;
    int grab = 0, no_touch = 0, no_wake = 0, debug_touch = 0, no_lock = 0;
    int no_power_key = 0;
    int allow_mtk_blank = 0;
    int stop_android = 0, daemon_mode = 0;
    int calibrate = 0, reset_area = 0;
    int swap_req = -1, flip_x = 0, flip_y = 0;
    int brightness = -1;
    int wake_locked = 0;
    struct FbDev fb;
    struct TouchDev td;
    struct PowerKey pk;
    struct UiHwInfo hw;
    struct Ui ui;
    struct FbdeskConfig cfg;
    char err[512];
    long long last_present = 0;
    int c;

    enum {
        OPT_SWAP = 1000, OPT_NOSWAP, OPT_FLIPX, OPT_FLIPY, OPT_NOTOUCH,
        OPT_NOWAKE, OPT_BRIGHT, OPT_SCAN, OPT_DEBUG_TOUCH, OPT_NOLOCK,
        OPT_CALIBRATE, OPT_RESET_AREA, OPT_MTK_FB_BLANK,
        OPT_POWER_KEY, OPT_NO_POWER_KEY, OPT_STOP_ANDROID
    };
    static const struct option longopts[] = {
        { "fb", required_argument, NULL, 'f' },
        { "touch", required_argument, NULL, 't' },
        { "grab", no_argument, NULL, 'g' },
        { "swap", no_argument, NULL, OPT_SWAP },
        { "no-swap", no_argument, NULL, OPT_NOSWAP },
        { "flip-x", no_argument, NULL, OPT_FLIPX },
        { "flip-y", no_argument, NULL, OPT_FLIPY },
        { "no-touch", no_argument, NULL, OPT_NOTOUCH },
        { "no-wake-lock", no_argument, NULL, OPT_NOWAKE },
        { "brightness", required_argument, NULL, OPT_BRIGHT },
        { "scan-input", no_argument, NULL, OPT_SCAN },
        { "debug-touch", no_argument, NULL, OPT_DEBUG_TOUCH },
        { "no-lock", no_argument, NULL, OPT_NOLOCK },
        { "calibrate", no_argument, NULL, OPT_CALIBRATE },
        { "reset-touch-area", no_argument, NULL, OPT_RESET_AREA },
        { "mtk-fb-blank", no_argument, NULL, OPT_MTK_FB_BLANK },
        { "power-key", required_argument, NULL, OPT_POWER_KEY },
        { "no-power-key", no_argument, NULL, OPT_NO_POWER_KEY },
        { "stop-android", no_argument, NULL, OPT_STOP_ANDROID },
        { "daemon", no_argument, NULL, 'd' },
        { "help", no_argument, NULL, 'h' },
        { "version", no_argument, NULL, 'v' },
        { NULL, 0, NULL, 0 }
    };

    ensure_android_path();
    setvbuf(stderr, NULL, _IOLBF, 0);
    setvbuf(stdout, NULL, _IOLBF, 0);
    while ((c = getopt_long(argc, argv, "f:t:ghvd", longopts, NULL)) != -1) {
        switch (c) {
        case 'f': fb_path = optarg; break;
        case 't': touch_path = optarg; break;
        case 'g': grab = 1; break;
        case OPT_SWAP: swap_req = 1; break;
        case OPT_NOSWAP: swap_req = 0; break;
        case OPT_FLIPX: flip_x = 1; break;
        case OPT_FLIPY: flip_y = 1; break;
        case OPT_NOTOUCH: no_touch = 1; break;
        case OPT_NOWAKE: no_wake = 1; break;
        case OPT_BRIGHT:
            brightness = atoi(optarg);
            if (brightness < 1) brightness = 1;
            if (brightness > 100) brightness = 100;
            break;
        case OPT_SCAN:
            touch_scan_report(stdout);
            return 0;
        case OPT_DEBUG_TOUCH:
            debug_touch = 1;
            break;
        case OPT_NOLOCK:
            no_lock = 1;
            break;
        case OPT_CALIBRATE:
            calibrate = 1;
            break;
        case OPT_RESET_AREA:
            reset_area = 1;
            break;
        case OPT_MTK_FB_BLANK:
            allow_mtk_blank = 1;
            break;
        case OPT_POWER_KEY:
            power_key_path = optarg;
            break;
        case OPT_NO_POWER_KEY:
            no_power_key = 1;
            break;
        case OPT_STOP_ANDROID:
            stop_android = 1;
            break;
        case 'd':
            daemon_mode = 1;
            break;
        case 'h': usage(stdout); return 0;
        case 'v': printf("fbdesk " FBDESK_VERSION "\n"); return 0;
        default: usage(stderr); return 2;
        }
    }
    if (optind < argc) {
        fprintf(stderr, "fbdesk: unexpected argument: %s\n", argv[optind]);
        usage(stderr);
        return 2;
    }

    /* Standalone full-screen calibration mode.  On success reload the
     * desktop without the startup lock, using the freshly saved area. */
    if (calibrate) {
        int rc;
        struct SysInfo si;

        /* Calibration is also a display mode: make sure a backlight left at
         * 0 by an earlier screen-off does not leave it invisible. */
        sysinfo_init(&si);
        if (brightness >= 0)
            sysinfo_set_brightness(&si, brightness);
        if (!no_wake && write_file("/sys/power/wake_lock", "fbdesk") == 0)
            wake_locked = 1;
        rc = calibration_run(fb_path, touch_path, swap_req, flip_x, flip_y,
                             grab);
        if (wake_locked)
            write_file("/sys/power/wake_unlock", "fbdesk");
        if (rc == 0)
            exec_self(argv, 0, 1);
        fprintf(stderr, "fbdesk: calibration failed; desktop not reloaded\n");
        return 1;
    }

    if (daemon_mode)
        daemonize_process();
    if (stop_android && android_services_stop() != 0)
        fprintf(stderr, "fbdesk: --stop-android failed (not Android or "
                        "SurfaceFlinger could not be stopped)\n");

    memset(&td, 0, sizeof(td));
    td.fd = -1;
    memset(&pk, 0, sizeof(pk));
    pk.fd = -1;
    if (fbdev_open(&fb, fb_path, err, sizeof(err)) != 0) {
        fprintf(stderr, "fbdesk: framebuffer: %s\n", err);
        fprintf(stderr, "fbdesk: need a 16/24/32bpp fbdev device and root; "
                        "try --fb /dev/graphics/fb0\n");
        return 1;
    }

    fb.allow_mtk_blank = allow_mtk_blank;
    config_load(&cfg);
    if (reset_area) {
        touch_area_reset();
        cfg.has_area = 0;
        fprintf(stderr, "fbdesk: saved touch area cleared\n");
    } else if (cfg.has_area) {
        struct TouchArea ta = cfg.area;
        if (ta.x >= 0 && ta.y >= 0 && ta.w > 0 && ta.h > 0 &&
            ta.x + ta.w <= fb.phys_w && ta.y + ta.h <= fb.phys_h &&
            ta.w >= fb.phys_w * 60 / 100 &&
            ta.h >= fb.phys_h * 30 / 100) {
            /* Paint the dead area black, then make the UI believe the
             * panel is only the calibrated rectangle. */
            fbdev_clear(&fb);
            fbdev_set_area(&fb, ta.x, ta.y, ta.w, ta.h);
        } else {
            fprintf(stderr, "fbdesk: saved touch area is invalid for "
                            "%dx%d, ignoring\n", fb.phys_w, fb.phys_h);
        }
    }

    memset(&hw, 0, sizeof(hw));
    hw.fb_w = fb.gfx.w;
    hw.fb_h = fb.gfx.h;
    hw.fb_bpp = fb.gfx.bpp;
    snprintf(hw.fb_path, sizeof(hw.fb_path), "%s", fb.path);
    snprintf(hw.fb_id, sizeof(hw.fb_id), "%s", fb.id);

    if (!no_touch) {
        if (touch_open(&td, touch_path, fb.phys_w, fb.phys_h, swap_req,
                       flip_x, flip_y, grab, err, sizeof(err)) == 0) {
            hw.touch_present = 1;
            snprintf(hw.touch_path, sizeof(hw.touch_path), "%s", td.path);
            snprintf(hw.touch_name, sizeof(hw.touch_name), "%s", td.name);
            snprintf(hw.touch_summary, sizeof(hw.touch_summary),
                     "raw %ux%u -> %dx%d, swap=%d flipx=%d flipy=%d",
                     (unsigned)td.info.x_range, (unsigned)td.info.y_range,
                     td.sw, td.sh, td.info.swap, td.info.flip_x, td.info.flip_y);
        } else {
            fprintf(stderr, "fbdesk: touch: %s\n", err);
            fprintf(stderr, "fbdesk: continuing without touch input\n");
            snprintf(hw.touch_summary, sizeof(hw.touch_summary), "not detected");
        }
    } else {
        snprintf(hw.touch_summary, sizeof(hw.touch_summary), "disabled");
    }

    if (!no_power_key) {
        if (power_key_open(&pk, power_key_path, 1, err, sizeof(err)) != 0) {
            fprintf(stderr, "fbdesk: power key: %s\n", err);
        }
    }

    if (cfg.has_language)
        lang_set(cfg.language ? LANG_ZH_CN : LANG_EN);
    else
        lang_set(LANG_EN);
    ui_init(&ui, fb.gfx.w, fb.gfx.h, &hw);
    ui.persist = 1;
    ui.stop_android = stop_android;
    if (cfg.has_lock_screen)
        ui.lockscreen_enabled = cfg.lock_screen ? 1 : 0;
    else
        ui.lockscreen_enabled = CONFIG_DEFAULT_LOCK_SCREEN ? 1 : 0;
    if (cfg.has_double_tap_wake)
        ui.double_tap_wake = cfg.double_tap_wake ? 1 : 0;
    else
        ui.double_tap_wake = 1;
    if (cfg.has_bar_height)
        ui_set_bar_height(&ui, cfg.bar_height);
    else
        ui_set_bar_height(&ui, CONFIG_DEFAULT_BAR_HEIGHT);
    if (cfg.has_status_margin_left) {
        int margin = cfg.status_margin_left;
        if (margin < STATUS_MARGIN_MIN)
            margin = STATUS_MARGIN_MIN;
        if (margin > STATUS_MARGIN_MAX)
            margin = STATUS_MARGIN_MAX;
        ui.status_margin_left = margin;
    } else {
        ui.status_margin_left = CONFIG_DEFAULT_STATUS_MARGIN_LEFT;
    }
    if (cfg.has_status_margin_right) {
        int margin = cfg.status_margin_right;
        if (margin < STATUS_MARGIN_MIN)
            margin = STATUS_MARGIN_MIN;
        if (margin > STATUS_MARGIN_MAX)
            margin = STATUS_MARGIN_MAX;
        ui.status_margin_right = margin;
    } else {
        ui.status_margin_right = CONFIG_DEFAULT_STATUS_MARGIN_RIGHT;
    }
    if (cfg.has_theme_accent)
        theme_set_accent_rgb(cfg.theme_accent);
    if (cfg.has_wifi_backend)
        ui.wifi_backend = cfg.wifi_backend;
    if (no_lock || !ui.lockscreen_enabled)
        ui.screen = SCR_HOME;
    if (cfg.has_brightness && cfg.brightness >= 1 &&
        ui.sys.bright.available) {
        int raw = cfg.brightness;
        if (raw > ui.sys.bright.max)
            raw = ui.sys.bright.max;
        sysinfo_set_brightness_raw(&ui.sys, raw);
    }
    if (cfg.has_timeout) {
        int t = cfg.off_timeout;
        if (t == 0 || t == 30 || t == 60 || t == 180 || t == 300 ||
            t == 600 || t == 1800)
            ui.off_timeout = t;
    } else {
        ui.off_timeout = CONFIG_DEFAULT_OFF_TIMEOUT;
    }
    if (brightness >= 0)
        sysinfo_set_brightness(&ui.sys, brightness);

    if (!no_wake) {
        if (write_file("/sys/power/wake_lock", "fbdesk") == 0)
            wake_locked = 1;
    }

    {
        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = on_signal;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGINT, &sa, NULL);
        sigaction(SIGTERM, &sa, NULL);
        sigaction(SIGHUP, &sa, NULL);
        signal(SIGPIPE, SIG_IGN);
    }

    fprintf(stderr, "fbdesk " FBDESK_VERSION "\n");
    fprintf(stderr, "  framebuffer %s: area %dx%d at (%d,%d), panel %dx%d, "
                    "%dbpp, stride %d, id %.31s\n",
            fb.path, fb.gfx.w, fb.gfx.h, fb.gfx.origin_x, fb.gfx.origin_y,
            fb.phys_w, fb.phys_h, fb.gfx.bpp, fb.gfx.stride, fb.id);
    if (td.fd >= 0) {
        fprintf(stderr, "  touch %s: \"%s\" raw x[%u..%u] y[%u..%u] -> "
                        "%dx%d swap=%d flipx=%d flipy=%d%s\n",
                td.path, td.name, td.info.xmin, td.info.xmax,
                td.info.ymin, td.info.ymax, td.sw, td.sh, td.info.swap,
                td.info.flip_x, td.info.flip_y, td.protocol_b ? " (MT-B)" : " (MT-A)");
    } else {
        fprintf(stderr, "  touch: none\n");
    }
    if (pk.fd >= 0) {
        fprintf(stderr, "  power key %s: \"%s\"%s\n", pk.path, pk.name,
                pk.grabbed ? " (grabbed)" : "");
    } else {
        fprintf(stderr, "  power key: none\n");
    }
    fprintf(stderr, "  battery: %s; backlight: %s; network: %s\n",
            ui.sys.bat.present ? ui.sys.bat.status : "not present",
            ui.sys.bright.available ? ui.sys.bright.path : "not found",
            ui.sys.has_ip ? ui.sys.ip : "no IPv4");

desktop_loop:
    while (!g_stop) {
        struct pollfd pfd[2 + TERM_MAX_TABS];
        int nfds = 1;
        int power_idx = -1;
        int pr;
        int tab_poll = 0;
        int ti;
        int wake_delay_ms = 0;
        int rendered = 0;
        time_t now;

        if (!fb.blank_failed && fb.blanked != (ui.screen_off ? 1 : 0)) {
            int was_blanked = fb.blanked;
            if (fbdev_blank(&fb, ui.screen_off) != 0) {
                fprintf(stderr, "fbdesk: FBIOBLANK %s failed: %s\n",
                        ui.screen_off ? "powerdown" : "unblank",
                        strerror(errno));
            } else if (was_blanked && !ui.screen_off) {
                /* MTKFB_POWERON resumes the display path, but the panel and
                 * first frame still need a short settle before the next
                 * render; Android's HWC/lights sequence is asynchronous too. */
                if (fb.blank_kind == 2)
                    wake_delay_ms = 200;
            }
        }
        if (wake_delay_ms > 0)
            usleep((useconds_t)wake_delay_ms * 1000);
        ui_long_press_tick(&ui);
        if (ui.dirty_valid && !ui.screen_off) {
            long long t = mono_ms();
            /* Coalesce touch-move storms and cap redraws at ~60 fps.  Only
             * the dirty rectangle is rendered and copied to /dev/fb0; on
             * MTK every present still triggers one display pan. */
            if (last_present == 0 || t - last_present >= 16) {
                struct Rect dr;
                if (ui_get_dirty(&ui, &dr)) {
                    gfx_set_clip(&fb.gfx, dr.x, dr.y, dr.w, dr.h);
                    ui_render(&ui, &fb.gfx);
                    fbdev_present_rect(&fb, dr.x, dr.y, dr.w, dr.h);
                    gfx_set_clip(&fb.gfx, 0, 0, fb.gfx.w, fb.gfx.h);
                    ui_clear_dirty(&ui);
                    rendered = 1;
                }
                last_present = mono_ms();
            }
        }
        if (rendered && !ui.screen_off && ui.wake_brightness_pending) {
            /* Backlight comes after the first resumed frame, as in Android's
             * lights HAL; setting it before the panel is ready can leave the
             * panel black on some MTK display paths. */
            if (ui.sys.bright.available && ui.saved_brightness > 0)
                sysinfo_set_brightness_raw(&ui.sys, ui.saved_brightness);
            ui.wake_brightness_pending = 0;
        }

        pfd[0].fd = td.fd;
        pfd[0].events = POLLIN;
        pfd[0].revents = 0;
        /* While the screen is off there is no visible terminal, so do not
         * poll/parse pty output and only wake once a second for the idle
         * bookkeeping; touch events still wake poll immediately. */
        if (!ui.screen_off) {
            for (ti = 0; ti < TERM_MAX_TABS; ti++) {
                int fd = ui_term_fd_at(&ui, ti);
                if (fd < 0)
                    continue;
                pfd[nfds].fd = fd;
                pfd[nfds].events = POLLIN;
                pfd[nfds].revents = 0;
                tab_poll++;
                nfds++;
            }
        }
        if (pk.fd >= 0) {
            power_idx = nfds;
            pfd[nfds].fd = pk.fd;
            pfd[nfds].events = POLLIN;
            pfd[nfds].revents = 0;
            nfds++;
        }
        {
            int timeout = ui.screen_off ? 1000 :
                          (ui.dirty_valid ? 5 :
                           (ui_cursor_blink_active(&ui) ? 50 : 200));
            int pk_rem = power_key_remaining_ms(&pk);
            if (ui.active_ctl == CTL_WIFI_NET && !ui.screen_off)
                timeout = 20;
            if (pk_rem >= 0 && pk_rem < timeout)
                timeout = pk_rem;
            if (timeout < 1)
                timeout = 1;
            pr = poll(pfd, nfds, timeout);
        }
        if (pr < 0) {
            if (errno == EINTR)
                continue;
            fprintf(stderr, "fbdesk: poll: %s\n", strerror(errno));
            break;
        }
        if (pfd[0].fd >= 0 && (pfd[0].revents & POLLIN)) {
            struct TouchEvent ev[32];
            int n = touch_read(&td, ev, 32), i;
            for (i = 0; i < n; i++) {
                static const char *const sname[] = { "HOME", "TERM", "SETTINGS", "LOCK" };
                int before = ui.screen;
                int lx = ev[i].x - fb.gfx.origin_x;
                int ly = ev[i].y - fb.gfx.origin_y;

                if (ev[i].type == TOUCH_DOWN) {
                    if (lx < 0 || ly < 0 || lx >= ui.w || ly >= ui.h)
                        continue;
                } else {
                    if (lx < 0) lx = 0;
                    if (ly < 0) ly = 0;
                    if (lx >= ui.w) lx = ui.w - 1;
                    if (ly >= ui.h) ly = ui.h - 1;
                }
                if (debug_touch)
                    fprintf(stderr, "touch %s x=%d y=%d\n",
                            ev[i].type == TOUCH_DOWN ? "DOWN" :
                            ev[i].type == TOUCH_MOVE ? "MOVE" : "UP",
                            lx, ly);
                if (ev[i].type == TOUCH_DOWN)
                    ui_touch_down(&ui, lx, ly);
                else if (ev[i].type == TOUCH_MOVE)
                    ui_touch_move(&ui, lx, ly);
                else
                    ui_touch_up(&ui, lx, ly);
                if (debug_touch && before != ui.screen)
                    fprintf(stderr, "screen %s -> %s\n",
                            sname[before < 0 || before > 3 ? 0 : before],
                            sname[ui.screen < 0 || ui.screen > 3 ? 0 : ui.screen]);
            }
            if (ui.calib_requested || ui.power_action)
                break;
        }
        {
            int pev = POWER_KEY_NONE;
            if (power_idx >= 0 && (pfd[power_idx].revents & POLLIN))
                pev = power_key_read(&pk);
            if (pev == POWER_KEY_SHORT) {
                if (debug_touch)
                    fprintf(stderr, "power key\n");
                ui_power_key(&ui);
            } else if (pev == POWER_KEY_LONG) {
                if (debug_touch)
                    fprintf(stderr, "power key long\n");
                ui_power_menu_open(&ui);
            } else if (power_key_check_long(&pk)) {
                /* Menu appears at 3s while still held, not on release. */
                if (debug_touch)
                    fprintf(stderr, "power key long\n");
                ui_power_menu_open(&ui);
            }
        }
        for (ti = 0; ti < tab_poll; ti++) {
            int pi = 1 + ti;
            int fd, idx;
            if (!(pfd[pi].revents & (POLLIN | POLLHUP | POLLERR)))
                continue;
            /* A tab may have been closed/switched by the touch handling
             * above; locate the tab again by its pty fd. */
            fd = pfd[pi].fd;
            for (idx = 0; idx < TERM_MAX_TABS; idx++) {
                if (ui_term_fd_at(&ui, idx) == fd) {
                    ui_term_pump_at(&ui, idx);
                    break;
                }
            }
        }
        now = time(NULL);
        ui_tick(&ui, now);
    }

    {
        int want_calib = ui.calib_requested;
        int power_action = ui.power_action;

        if (power_action == 3) {
            /* Exit button: fall through to the normal display cleanup so
             * SurfaceFlinger can be restored by atexit after fbdev_close. */
            power_action = 0;
            ui.power_action = 0;
        }
        if (want_calib) {
            int rc;

            /* Run the calibration in this process instead of re-execing:
             * the terminal pty sessions and their scrollback live in this
             * process and must keep running while the area changes. */
            ui.calib_requested = 0;
            touch_close(&td);
            fbdev_close(&fb);
            rc = calibration_run(fb_path, touch_path, swap_req, flip_x,
                                 flip_y, grab);
            if (fbdev_open(&fb, fb_path, err, sizeof(err)) != 0) {
                fprintf(stderr, "fbdesk: framebuffer after calibration: %s\n",
                        err);
                ui_free(&ui);
                return 1;
            }
            fb.allow_mtk_blank = allow_mtk_blank;
            config_load(&cfg);
            fbdev_clear(&fb);
            if (cfg.has_area) {
                struct TouchArea ta = cfg.area;
                if (ta.x >= 0 && ta.y >= 0 && ta.w > 0 && ta.h > 0 &&
                    ta.x + ta.w <= fb.phys_w && ta.y + ta.h <= fb.phys_h &&
                    ta.w >= fb.phys_w * 60 / 100 &&
                    ta.h >= fb.phys_h * 30 / 100) {
                    fbdev_set_area(&fb, ta.x, ta.y, ta.w, ta.h);
                } else {
                    fprintf(stderr, "fbdesk: saved touch area is invalid for "
                                    "%dx%d, ignoring\n",
                            fb.phys_w, fb.phys_h);
                }
            }
            memset(&td, 0, sizeof(td));
            td.fd = -1;
            memset(&hw, 0, sizeof(hw));
            hw.fb_w = fb.gfx.w;
            hw.fb_h = fb.gfx.h;
            hw.fb_bpp = fb.gfx.bpp;
            snprintf(hw.fb_path, sizeof(hw.fb_path), "%s", fb.path);
            snprintf(hw.fb_id, sizeof(hw.fb_id), "%s", fb.id);
            if (!no_touch) {
                if (touch_open(&td, touch_path, fb.phys_w, fb.phys_h,
                               swap_req, flip_x, flip_y, grab, err,
                               sizeof(err)) == 0) {
                    hw.touch_present = 1;
                    snprintf(hw.touch_path, sizeof(hw.touch_path), "%s",
                             td.path);
                    snprintf(hw.touch_name, sizeof(hw.touch_name), "%s",
                             td.name);
                    snprintf(hw.touch_summary, sizeof(hw.touch_summary),
                             "raw %ux%u -> %dx%d, swap=%d flipx=%d flipy=%d",
                             (unsigned)td.info.x_range,
                             (unsigned)td.info.y_range, td.sw, td.sh,
                             td.info.swap, td.info.flip_x, td.info.flip_y);
                } else {
                    fprintf(stderr, "fbdesk: touch after calibration: %s\n",
                            err);
                    snprintf(hw.touch_summary, sizeof(hw.touch_summary),
                             "not detected");
                }
            } else {
                snprintf(hw.touch_summary, sizeof(hw.touch_summary),
                         "disabled");
            }
            ui_reinit_preserving_term(&ui, fb.gfx.w, fb.gfx.h, &hw);
            fprintf(stderr, "fbdesk: reloaded after calibration: "
                            "area %dx%d at (%d,%d), rc=%d\n",
                    fb.gfx.w, fb.gfx.h, fb.gfx.origin_x, fb.gfx.origin_y,
                    rc);
            goto desktop_loop;
        }
        if (wake_locked)
            write_file("/sys/power/wake_unlock", "fbdesk");
        if (power_action) {
            do_power_action(power_action);
            return 1;
        }
        /* Do not leave the panel dark/dim if we exit while the idle
         * screen-off or pre-off dim is active. */
        if ((ui.screen_off || ui.dimmed || ui.wake_brightness_pending) &&
            ui.saved_brightness > 0)
            sysinfo_set_brightness_raw(&ui.sys, ui.saved_brightness);
        /* Leave a black panel behind instead of freezing the last desktop
         * frame on screen after the program exits. */
        fbdev_clear(&fb);
        ui_free(&ui);
        power_key_close(&pk);
        touch_close(&td);
        fbdev_close(&fb);
    }
    return 0;
}
