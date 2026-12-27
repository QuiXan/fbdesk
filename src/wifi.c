#define _GNU_SOURCE
#include "wifi.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define WIFI_CMD_OUT 16384

static const char *const backend_names[WIFI_BACKEND_COUNT] = {
    "wpa_cli", "iwctl",
};

const char *wifi_backend_name(int backend)
{
    if (backend < 0 || backend >= WIFI_BACKEND_COUNT)
        return "none";
    return backend_names[backend];
}

/* Run argv and capture stdout.  stderr/stdin are redirected to /dev/null so
 * backend warnings cannot corrupt the fbdev screen. */
static long long mono_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Capture stdout, but never let a stuck vendor helper freeze the framebuffer
 * UI forever.  This is important on Android, where /vendor/bin/wpa_cli
 * exists but the control socket is owned by Android's Wi-Fi stack and a
 * status query can hang for many seconds.  Returns -2 on timeout. */
static int run_cmd_timeout(char *const argv[], char *out, size_t outsz,
                           int timeout_ms)
{
    int p[2], status = 0;
    pid_t pid;
    size_t len = 0;
    char buf[512];
    ssize_t n;
    int timed_out = 0;
    long long deadline;

    if (out && outsz)
        out[0] = 0;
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
        execvp(argv[0], argv);
        _exit(127);
    }
    close(p[1]);
    deadline = mono_ms() + timeout_ms;
    for (;;) {
        struct pollfd pfd;
        int remain = (int)(deadline - mono_ms());
        int pr;

        if (remain < 0)
            remain = 0;
        pfd.fd = p[0];
        pfd.events = POLLIN;
        pfd.revents = 0;
        pr = poll(&pfd, 1, remain);
        if (pr < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (pr == 0) {
            timed_out = 1;
            break;
        }
        n = read(p[0], buf, sizeof(buf));
        if (n > 0) {
            if (out && outsz > 1 && len + 1 < outsz) {
                size_t room = outsz - 1 - len;
                size_t copy = (size_t)n < room ? (size_t)n : room;
                memcpy(out + len, buf, copy);
                len += copy;
            }
            continue;
        }
        if (n == 0)
            break;
        if (errno == EINTR)
            continue;
        break;
    }
    close(p[0]);
    if (timed_out)
        kill(pid, SIGKILL);
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    if (out && outsz)
        out[len] = 0;
    if (timed_out)
        return -2;
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    return -1;
}

static int run_cmd(char *const argv[], char *out, size_t outsz)
{
    return run_cmd_timeout(argv, out, outsz, 2000);
}

static int command_exists(const char *name)
{
    const char *path = getenv("PATH");
    char candidate[512];

    if (!path || !*path)
        return 0;
    while (*path) {
        const char *end = strchr(path, ':');
        size_t n = end ? (size_t)(end - path) : strlen(path);
        if (n == 0) {
            if (snprintf(candidate, sizeof(candidate), "./%s", name) >
                    (int)sizeof(candidate) - 1)
                candidate[sizeof(candidate) - 1] = 0;
        } else {
            if (n + 1 + strlen(name) >= sizeof(candidate))
                n = sizeof(candidate) - 2 - strlen(name);
            memcpy(candidate, path, n);
            candidate[n] = '/';
            snprintf(candidate + n + 1, sizeof(candidate) - n - 1, "%s", name);
        }
        if (access(candidate, X_OK) == 0)
            return 1;
        if (!end)
            break;
        path = end + 1;
    }
    {
        static const char *const extra[] = {
            "/usr/sbin", "/usr/bin", "/sbin", "/bin", NULL,
        };
        int i;
        for (i = 0; extra[i]; i++) {
            snprintf(candidate, sizeof(candidate), "%s/%s", extra[i], name);
            if (access(candidate, X_OK) == 0)
                return 1;
        }
    }
    return 0;
}

int wifi_backend_available(int backend)
{
    if (backend < 0 || backend >= WIFI_BACKEND_COUNT)
        return 0;
    return command_exists(backend_names[backend]);
}

int wifi_default_backend(void)
{
    int i;

    for (i = 0; i < WIFI_BACKEND_COUNT; i++) {
        if (wifi_backend_available(i))
            return i;
    }
    return WIFI_BACKEND_NONE;
}

static const char *wifi_interface(void)
{
    static char ifname[16];
    DIR *d;
    struct dirent *de;

    if (ifname[0])
        return ifname;
    d = opendir("/sys/class/net");
    if (d) {
        while ((de = readdir(d)) != NULL) {
            if (strncmp(de->d_name, "wlan", 4) == 0 ||
                strncmp(de->d_name, "wlp", 3) == 0) {
                snprintf(ifname, sizeof(ifname), "%.15s", de->d_name);
                break;
            }
        }
        closedir(d);
    }
    if (!ifname[0])
        snprintf(ifname, sizeof(ifname), "wlan0");
    return ifname;
}

static char *trim(char *s)
{
    char *end;

    while (*s && isspace((unsigned char)*s))
        s++;
    end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1]))
        *--end = 0;
    return s;
}

static int value_after(const char *out, const char *key, char *dst, size_t n)
{
    const char *p = out;
    size_t klen = strlen(key);

    while (p && *p) {
        const char *e = strchr(p, '\n');
        if (strncmp(p, key, klen) == 0) {
            const char *v = p + klen;
            size_t len;
            while (*v == ' ' || *v == '\t')
                v++;
            len = e ? (size_t)(e - v) : strlen(v);
            while (len > 0 && (v[len - 1] == '\r' || v[len - 1] == ' ' ||
                               v[len - 1] == '\t'))
                len--;
            if (len >= n)
                len = n - 1;
            memcpy(dst, v, len);
            dst[len] = 0;
            return 1;
        }
        p = e ? e + 1 : NULL;
    }
    return 0;
}

static int iface_is_up(const char *iface)
{
    char out[1024];
    char *argv_ip[] = { "ip", "link", "show", (char *)iface, NULL };
    char *argv_ifconfig[] = { "ifconfig", (char *)iface, NULL };

    if (run_cmd_timeout(argv_ip, out, sizeof(out), 500) == 0)
        return strstr(out, "UP") != NULL;
    if (run_cmd_timeout(argv_ifconfig, out, sizeof(out), 500) == 0)
        return strstr(out, "UP") != NULL;
    return 0;
}

static int hexval(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* wpa_cli prints SSIDs with non-printable bytes escaped as \xNN. */
static void decode_wpa_ssid(char *dst, size_t n, const char *src)
{
    size_t j = 0;

    while (*src && j + 1 < n) {
        if (src[0] == '\\' && src[1] == 'x' &&
            hexval((unsigned char)src[2]) >= 0 &&
            hexval((unsigned char)src[3]) >= 0) {
            int v = (hexval((unsigned char)src[2]) << 4) |
                    hexval((unsigned char)src[3]);
            if (v >= 32)
                dst[j++] = (char)v;
            src += 4;
        } else if (src[0] == '\\' && src[1]) {
            dst[j++] = src[1];
            src += 2;
        } else {
            unsigned char c = (unsigned char)*src;
            if (c >= 32)
                dst[j++] = (char)c;
            src++;
        }
    }
    dst[j] = 0;
}

static int status_wpa(struct WifiStatus *st)
{
    char out[WIFI_CMD_OUT], rawssid[WIFI_SSID_MAX];
    char *argv[] = { "wpa_cli", "-i", (char *)wifi_interface(), "status", NULL };
    int rc;

    rc = run_cmd_timeout(argv, out, sizeof(out), 400);
    if (rc == -2)
        return WIFI_BACKEND_UNAVAILABLE;
    if (rc != 0)
        return -1;
    memset(st, 0, sizeof(*st));
    st->enabled = iface_is_up(wifi_interface());
    rawssid[0] = 0;
    value_after(out, "ssid=", rawssid, sizeof(rawssid));
    decode_wpa_ssid(st->ssid, sizeof(st->ssid), rawssid);
    if (strstr(out, "wpa_state=COMPLETED") && st->ssid[0])
        st->connected = 1;
    return 0;
}

static int status_iwctl(struct WifiStatus *st)
{
    char out[WIFI_CMD_OUT], dev[WIFI_CMD_OUT];
    char *st_argv[] = { "iwctl", "station", (char *)wifi_interface(),
                        "show", NULL };
    char *dev_argv[] = { "iwctl", "device", (char *)wifi_interface(),
                         "show", NULL };
    char state[64];

    {
        int rc = run_cmd_timeout(st_argv, out, sizeof(out), 400);
        if (rc == -2)
            return WIFI_BACKEND_UNAVAILABLE;
        if (rc != 0)
            return -1;
    }
    memset(st, 0, sizeof(*st));
    st->enabled = 1;
    if (run_cmd_timeout(dev_argv, dev, sizeof(dev), 400) == 0) {
        char powered[32];
        if (value_after(dev, "Powered:", powered, sizeof(powered)))
            st->enabled = strcasecmp(powered, "yes") == 0;
    }
    if (value_after(out, "State:", state, sizeof(state)) &&
        strcasecmp(state, "connected") == 0)
        st->connected = 1;
    if (!value_after(out, "Connected network:", st->ssid, sizeof(st->ssid)))
        value_after(out, "SSID:", st->ssid, sizeof(st->ssid));
    if (!st->ssid[0])
        st->connected = 0;
    return 0;
}

int wifi_status(int backend, struct WifiStatus *st)
{
    memset(st, 0, sizeof(*st));
    if (!wifi_backend_available(backend))
        return -1;
    switch (backend) {
    case WIFI_BACKEND_WPA_CLI:
        return status_wpa(st);
    case WIFI_BACKEND_IWCTL:
        return status_iwctl(st);
    default:
        return -1;
    }
}

int wifi_set_enabled(int backend, int on)
{
    char *argv[8];
    char out[512];

    if (!wifi_backend_available(backend))
        return -1;
    switch (backend) {
    case WIFI_BACKEND_WPA_CLI: {
        char *ip_argv[] = { "ip", "link", "set", (char *)wifi_interface(),
                            on ? "up" : "down", NULL };
        char *if_argv[] = { "ifconfig", (char *)wifi_interface(),
                            on ? "up" : "down", NULL };
        if (run_cmd(ip_argv, out, sizeof(out)) == 0)
            return 0;
        if (run_cmd(if_argv, out, sizeof(out)) == 0)
            return 0;
        return -1;
    }
    case WIFI_BACKEND_IWCTL:
        argv[0] = "iwctl";
        argv[1] = "device";
        argv[2] = (char *)wifi_interface();
        argv[3] = "set-powered";
        argv[4] = on ? "on" : "off";
        argv[5] = NULL;
        return run_cmd(argv, out, sizeof(out)) == 0 ? 0 : -1;
    default:
        return -1;
    }
}

static void add_network(struct WifiNetwork *list, int *count, int max,
                        const char *ssid, int signal, int secured, int connected)
{
    int i;

    if (!ssid || !ssid[0] || strstr(ssid, "NVRAM WARNING"))
        return;
    {
        const unsigned char *sp = (const unsigned char *)ssid;
        while (*sp) {
            if (*sp < 32)
                return;
            sp++;
        }
    }
    for (i = 0; i < *count; i++) {
        if (strcmp(list[i].ssid, ssid) == 0) {
            if (signal > list[i].signal)
                list[i].signal = signal;
            list[i].secured |= secured;
            list[i].connected |= connected;
            return;
        }
    }
    if (*count >= max)
        return;
    snprintf(list[*count].ssid, sizeof(list[*count].ssid), "%s", ssid);
    list[*count].signal = signal;
    list[*count].secured = secured;
    list[*count].connected = connected;
    (*count)++;
}

static int network_cmp(const void *a, const void *b)
{
    const struct WifiNetwork *na = a, *nb = b;

    if (na->connected != nb->connected)
        return nb->connected - na->connected;
    if (na->signal != nb->signal)
        return nb->signal - na->signal;
    return strcmp(na->ssid, nb->ssid);
}

static int scan_wpa(struct WifiNetwork *list, int max)
{
    char out[WIFI_CMD_OUT];
    struct WifiStatus st;
    char *scan_argv[] = { "wpa_cli", "-i", (char *)wifi_interface(), "scan",
                          NULL };
    char *res_argv[] = { "wpa_cli", "-i", (char *)wifi_interface(),
                         "scan_results", NULL };
    char *p;
    int count = 0;

    (void)run_cmd(scan_argv, out, sizeof(out));
    usleep(700000);
    if (run_cmd(res_argv, out, sizeof(out)) != 0)
        return -1;
    memset(&st, 0, sizeof(st));
    if (status_wpa(&st) != 0)
        memset(&st, 0, sizeof(st));
    p = out;
    while (p && *p) {
        char *e = strchr(p, '\n');
        char *f1, *f2, *f3, *f4, *ssid, *flags;
        int signal, secured;

        if (e)
            *e = 0;
        if (strncmp(p, "bssid", 5) == 0 ||
            strncmp(p, "Selected", 8) == 0) {
            p = e ? e + 1 : NULL;
            continue;
        }
        f1 = strchr(p, '\t');
        f2 = f1 ? strchr(f1 + 1, '\t') : NULL;
        f3 = f2 ? strchr(f2 + 1, '\t') : NULL;
        f4 = f3 ? strchr(f3 + 1, '\t') : NULL;
        if (!f4) {
            p = e ? e + 1 : NULL;
            continue;
        }
        *f1++ = 0;
        *f2++ = 0;
        *f3++ = 0;
        *f4++ = 0;
        ssid = f4;
        flags = f3;
        signal = atoi(f2);
        if (signal <= -100)
            signal = 0;
        else if (signal >= -50)
            signal = 100;
        else
            signal = (signal + 100) * 2;
        secured = strstr(flags, "WPA") || strstr(flags, "RSN") ||
                  strstr(flags, "SAE") || strstr(flags, "WEP");
        {
            char decoded[WIFI_SSID_MAX];
            decode_wpa_ssid(decoded, sizeof(decoded), trim(ssid));
            add_network(list, &count, max, decoded, signal, secured,
                        st.connected && strcmp(st.ssid, decoded) == 0);
        }
        p = e ? e + 1 : NULL;
    }
    qsort(list, (size_t)count, sizeof(list[0]), network_cmp);
    return count;
}

static int split_iwctl(char *s, char **name, char **security, char **signal)
{
    char *end = s + strlen(s);
    char *p;

    while (end > s && isspace((unsigned char)end[-1]))
        *--end = 0;
    p = end;
    while (p > s && !isspace((unsigned char)p[-1]))
        p--;
    if (p == s)
        return -1;
    *signal = p;
    while (p > s && isspace((unsigned char)p[-1]))
        *--p = 0;
    {
        char *q = p;
        while (q > s && !isspace((unsigned char)q[-1]))
            q--;
        if (q == s)
            return -1;
        *security = q;
        while (q > s && isspace((unsigned char)q[-1]))
            *--q = 0;
    }
    *name = s;
    return 0;
}

static int scan_iwctl(struct WifiNetwork *list, int max)
{
    char out[WIFI_CMD_OUT];
    struct WifiStatus st;
    char *scan_argv[] = { "iwctl", "station", (char *)wifi_interface(),
                          "scan", NULL };
    char *get_argv[] = { "iwctl", "station", (char *)wifi_interface(),
                         "get-networks", NULL };
    char *p;
    int count = 0;

    (void)run_cmd(scan_argv, out, sizeof(out));
    usleep(900000);
    if (run_cmd(get_argv, out, sizeof(out)) != 0)
        return -1;
    memset(&st, 0, sizeof(st));
    if (status_iwctl(&st) != 0)
        memset(&st, 0, sizeof(st));
    p = out;
    while (p && *p) {
        char *e = strchr(p, '\n');
        char *line, *name, *security, *sig;
        int connected = 0, stars = 0, secured;

        if (e)
            *e = 0;
        line = trim(p);
        if (!line[0] || strncmp(line, "Network name", 12) == 0 ||
            line[0] == '-') {
            p = e ? e + 1 : NULL;
            continue;
        }
        if (line[0] == '>') {
            connected = 1;
            line = trim(line + 1);
        }
        if (split_iwctl(line, &name, &security, &sig) != 0) {
            p = e ? e + 1 : NULL;
            continue;
        }
        while (*sig == '*') {
            stars++;
            sig++;
        }
        secured = strcasecmp(security, "open") != 0;
        add_network(list, &count, max, trim(name), stars * 25, secured,
                    connected || (st.connected && strcmp(st.ssid, name) == 0));
        p = e ? e + 1 : NULL;
    }
    qsort(list, (size_t)count, sizeof(list[0]), network_cmp);
    return count;
}

int wifi_scan(int backend, struct WifiNetwork *list, int max)
{
    if (!wifi_backend_available(backend))
        return -1;
    if (max > WIFI_MAX_NETWORKS)
        max = WIFI_MAX_NETWORKS;
    switch (backend) {
    case WIFI_BACKEND_WPA_CLI:
        return scan_wpa(list, max);
    case WIFI_BACKEND_IWCTL:
        return scan_iwctl(list, max);
    default:
        return -1;
    }
}

static void quote_wpa(char *dst, size_t n, const char *src)
{
    size_t j = 0;

    if (n < 3)
        return;
    dst[j++] = '"';
    while (*src && j + 3 < n) {
        if (*src == '"' || *src == '\\')
            dst[j++] = '\\';
        dst[j++] = *src++;
    }
    dst[j++] = '"';
    dst[j] = 0;
}

static int wpa_add_network_id(const char *out)
{
    const char *p = out;
    int id = -1;

    while (p && *p) {
        const char *e = strchr(p, '\n');
        char line[64];
        size_t len = e ? (size_t)(e - p) : strlen(p);

        if (len >= sizeof(line))
            len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = 0;
        p = trim(line);
        if (p[0] && strspn(p, "0123456789") == strlen(p))
            id = atoi(p);
        p = e ? e + 1 : NULL;
    }
    return id;
}

static int wpa_set_network(int id, const char *field, const char *value)
{
    char idbuf[32], out[2048];
    char *argv[] = { "wpa_cli", "-i", (char *)wifi_interface(),
                     "set_network", idbuf, (char *)field, (char *)value,
                     NULL };

    snprintf(idbuf, sizeof(idbuf), "%d", id);
    return run_cmd(argv, out, sizeof(out)) == 0 ? 0 : -1;
}

static int wpa_get_network_value(int id, const char *field, char *out,
                                 size_t outsz)
{
    char idbuf[32];
    char *argv[] = { "wpa_cli", "-i", (char *)wifi_interface(),
                     "get_network", idbuf, (char *)field, NULL };

    snprintf(idbuf, sizeof(idbuf), "%d", id);
    out[0] = 0;
    if (run_cmd(argv, out, outsz) != 0)
        return -1;
    trim(out);
    if (strcmp(out, "FAIL") == 0 || !out[0])
        return -1;
    return 0;
}

/* Find an existing wpa_supplicant network for this SSID.  Prefer the
 * currently selected entry when history contains duplicates, but never
 * add another one.  Returns 1 (found), 0 (not found) or -1 (error). */
static int wpa_find_network(const char *ssid, int *id_out)
{
    char out[WIFI_CMD_OUT];
    char *argv[] = { "wpa_cli", "-i", (char *)wifi_interface(),
                     "list_networks", NULL };
    char *p;
    int best = -1, current = -1;

    if (run_cmd(argv, out, sizeof(out)) != 0)
        return -1;
    p = out;
    while (p && *p) {
        char *e = strchr(p, '\n');
        char *f1, *f2, *f3;
        int id;

        if (e)
            *e = 0;
        f1 = strchr(p, '\t');
        f2 = f1 ? strchr(f1 + 1, '\t') : NULL;
        f3 = f2 ? strchr(f2 + 1, '\t') : NULL;
        if (f1 && f2 && f3) {
            char decoded[WIFI_SSID_MAX];
            *f1++ = 0;
            *f2++ = 0;
            *f3++ = 0;
            id = atoi(p);
            if (id >= 0) {
                decode_wpa_ssid(decoded, sizeof(decoded), trim(f1));
                if (strcmp(decoded, ssid) == 0) {
                    if (strstr(f3, "CURRENT"))
                        current = id;
                    if (best < 0)
                        best = id;
                }
            }
        }
        p = e ? e + 1 : NULL;
    }
    if (current >= 0)
        best = current;
    if (best >= 0) {
        if (id_out)
            *id_out = best;
        return 1;
    }
    return 0;
}

static int wpa_key_mgmt_secure(const char *km)
{
    if (!km || !km[0])
        return 0;
    return strcasecmp(km, "NONE") != 0;
}

static int connect_wpa(const char *ssid, const char *password, int hidden)
{
    char out[16384], idbuf[32], qssid[256], qpsk[256], km[128];
    char scan[16];
    char *add_argv[] = { "wpa_cli", "-i", (char *)wifi_interface(),
                         "add_network", NULL };
    int id, found, changed = 0, want_secure = password && password[0];

    found = wpa_find_network(ssid, &id);
    if (found < 0)
        return -1;
    if (!found) {
        if (run_cmd(add_argv, out, sizeof(out)) != 0)
            return -1;
        id = wpa_add_network_id(out);
        if (id < 0)
            return -1;
        quote_wpa(qssid, sizeof(qssid), ssid);
        if (wpa_set_network(id, "ssid", qssid) != 0)
            return -1;
        if (want_secure) {
            quote_wpa(qpsk, sizeof(qpsk), password);
            if (wpa_set_network(id, "psk", qpsk) != 0)
                return -1;
        } else if (wpa_set_network(id, "key_mgmt", "NONE") != 0) {
            return -1;
        }
        if (hidden && wpa_set_network(id, "scan_ssid", "1") != 0)
            return -1;
        changed = 1;
    } else {
        int have_km = wpa_get_network_value(id, "key_mgmt", km, sizeof(km)) == 0;
        int cur_secure = have_km && wpa_key_mgmt_secure(km);

        if (hidden) {
            if (wpa_get_network_value(id, "scan_ssid", scan, sizeof(scan)) != 0 ||
                strcmp(scan, "1") != 0) {
                if (wpa_set_network(id, "scan_ssid", "1") != 0)
                    return -1;
                changed = 1;
            }
        }
        if (have_km && want_secure != cur_secure) {
            if (want_secure) {
                quote_wpa(qpsk, sizeof(qpsk), password);
                if (wpa_set_network(id, "key_mgmt", "WPA-PSK") != 0 ||
                    wpa_set_network(id, "psk", qpsk) != 0)
                    return -1;
            } else if (wpa_set_network(id, "key_mgmt", "NONE") != 0) {
                return -1;
            }
            changed = 1;
        }
        /* For an existing secured entry the password is already stored.
         * Do not rewrite wpa_supplicant.conf every time the user selects
         * the same network. */
    }
    snprintf(idbuf, sizeof(idbuf), "%d", id);
    {
        char *argv[] = { "wpa_cli", "-i", (char *)wifi_interface(),
                         "enable_network", idbuf, NULL };
        (void)run_cmd(argv, out, sizeof(out));
    }
    {
        char *argv[] = { "wpa_cli", "-i", (char *)wifi_interface(),
                         "select_network", idbuf, NULL };
        if (run_cmd(argv, out, sizeof(out)) != 0)
            return -1;
    }
    if (changed) {
        char *argv[] = { "wpa_cli", "-i", (char *)wifi_interface(),
                         "save_config", NULL };
        (void)run_cmd(argv, out, sizeof(out));
    }
    return 0;
}

static int connect_iwctl(const char *ssid, const char *password, int hidden)
{
    char out[2048];
    char passarg[256];
    char *argv[10];
    int argc = 0;

    argv[argc++] = "iwctl";
    if (password && password[0]) {
        snprintf(passarg, sizeof(passarg), "--passphrase=%s", password);
        argv[argc++] = passarg;
    }
    argv[argc++] = "station";
    argv[argc++] = (char *)wifi_interface();
    argv[argc++] = hidden ? "connect-hidden" : "connect";
    argv[argc++] = (char *)ssid;
    argv[argc] = NULL;
    return run_cmd(argv, out, sizeof(out)) == 0 ? 0 : -1;
}

static int wifi_connect_internal(int backend, const char *ssid,
                                 const char *password, int hidden)
{
    if (!wifi_backend_available(backend) || !ssid || !ssid[0])
        return -1;
    if (backend == WIFI_BACKEND_WPA_CLI)
        return connect_wpa(ssid, password, hidden);
    if (backend == WIFI_BACKEND_IWCTL)
        return connect_iwctl(ssid, password, hidden);
    return -1;
}

int wifi_connect(int backend, const char *ssid, const char *password)
{
    return wifi_connect_internal(backend, ssid, password, 0);
}

int wifi_connect_hidden(int backend, const char *ssid, const char *password)
{
    return wifi_connect_internal(backend, ssid, password, 1);
}
