#define _GNU_SOURCE
#include "wifi.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define WIFI_CMD_OUT 16384

static const char *const backend_names[WIFI_BACKEND_COUNT] = {
    "wpa_cli", "iwctl", "nmcli",
};

const char *wifi_backend_name(int backend)
{
    if (backend < 0 || backend >= WIFI_BACKEND_COUNT)
        return "none";
    return backend_names[backend];
}

/* Run argv and capture stdout.  stderr/stdin are redirected to /dev/null so
 * backend warnings cannot corrupt the fbdev screen. */
static int run_cmd(char *const argv[], char *out, size_t outsz)
{
    int p[2], status = 0;
    pid_t pid;
    size_t len = 0;
    char buf[512];
    ssize_t n;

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
    while ((n = read(p[0], buf, sizeof(buf))) > 0) {
        if (out && outsz > 1 && len + 1 < outsz) {
            size_t room = outsz - 1 - len;
            size_t copy = (size_t)n < room ? (size_t)n : room;
            memcpy(out + len, buf, copy);
            len += copy;
        }
    }
    close(p[0]);
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    if (out && outsz)
        out[len] = 0;
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    return -1;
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

    if (run_cmd(argv_ip, out, sizeof(out)) == 0)
        return strstr(out, "UP") != NULL;
    if (run_cmd(argv_ifconfig, out, sizeof(out)) == 0)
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

    if (run_cmd(argv, out, sizeof(out)) != 0)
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

    if (run_cmd(st_argv, out, sizeof(out)) != 0)
        return -1;
    memset(st, 0, sizeof(*st));
    st->enabled = 1;
    if (run_cmd(dev_argv, dev, sizeof(dev)) == 0) {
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

static char *nmcli_unescape(char *s)
{
    char *r = s, *w = s;

    while (*r) {
        if (*r == '\\' && r[1]) {
            *w++ = r[1];
            r += 2;
        } else {
            *w++ = *r++;
        }
    }
    *w = 0;
    return s;
}

static int status_nmcli(struct WifiStatus *st)
{
    char out[WIFI_CMD_OUT];
    char *radio_argv[] = { "nmcli", "radio", "wifi", NULL };
    char *list_argv[] = { "nmcli", "-t", "-f", "active,ssid", "dev", "wifi",
                          NULL };
    char *p;

    memset(st, 0, sizeof(*st));
    if (run_cmd(radio_argv, out, sizeof(out)) != 0)
        return -1;
    p = trim(out);
    st->enabled = strncasecmp(p, "enabled", 7) == 0;
    if (run_cmd(list_argv, out, sizeof(out)) != 0)
        return 0;
    p = out;
    while (p && *p) {
        char *e = strchr(p, '\n');
        char *colon;
        if (e)
            *e = 0;
        colon = strchr(p, ':');
        if (colon) {
            *colon = 0;
            if (strcmp(trim(p), "yes") == 0) {
                snprintf(st->ssid, sizeof(st->ssid), "%s",
                         nmcli_unescape(colon + 1));
                st->connected = 1;
                break;
            }
        }
        p = e ? e + 1 : NULL;
    }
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
    case WIFI_BACKEND_NMCLI:
        return status_nmcli(st);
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
    case WIFI_BACKEND_NMCLI:
        argv[0] = "nmcli";
        argv[1] = "radio";
        argv[2] = "wifi";
        argv[3] = on ? "on" : "off";
        argv[4] = NULL;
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

static int split_nmcli(char *line, char **fields, int max_fields)
{
    char *r = line, *w = line;
    int n = 1;

    fields[0] = w;
    while (*r) {
        if (*r == '\\' && r[1]) {
            *w++ = r[1];
            r += 2;
        } else if (*r == ':' && n < max_fields) {
            *w++ = 0;
            fields[n++] = w;
            r++;
        } else {
            *w++ = *r++;
        }
    }
    *w = 0;
    return n;
}

static int scan_nmcli(struct WifiNetwork *list, int max)
{
    char out[WIFI_CMD_OUT];
    struct WifiStatus st;
    char *argv[] = { "nmcli", "-t", "-f", "SSID,SIGNAL,SECURITY", "dev",
                     "wifi", "list", "--rescan", "yes", NULL };
    char *p;
    int count = 0;

    if (run_cmd(argv, out, sizeof(out)) != 0)
        return -1;
    memset(&st, 0, sizeof(st));
    if (status_nmcli(&st) != 0)
        memset(&st, 0, sizeof(st));
    p = out;
    while (p && *p) {
        char *e = strchr(p, '\n');
        char *f[3];
        int n, secured;

        if (e)
            *e = 0;
        if (!p[0]) {
            p = e ? e + 1 : NULL;
            continue;
        }
        n = split_nmcli(p, f, 3);
        if (n >= 3 && f[0][0]) {
            secured = f[2][0] && strcmp(f[2], "--") != 0 &&
                      strcmp(f[2], "open") != 0;
            add_network(list, &count, max, f[0], atoi(f[1]), secured,
                        st.connected && strcmp(st.ssid, f[0]) == 0);
        }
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
    case WIFI_BACKEND_NMCLI:
        return scan_nmcli(list, max);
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

static int connect_wpa(const char *ssid, const char *password)
{
    char out[4096], idbuf[32], qssid[256], qpsk[256];
    char *add_argv[] = { "wpa_cli", "-i", (char *)wifi_interface(),
                         "add_network", NULL };
    char *argv[9];
    int id;

    if (run_cmd(add_argv, out, sizeof(out)) != 0)
        return -1;
    id = wpa_add_network_id(out);
    if (id < 0)
        return -1;
    snprintf(idbuf, sizeof(idbuf), "%d", id);
    quote_wpa(qssid, sizeof(qssid), ssid);
    argv[0] = "wpa_cli";
    argv[1] = "-i";
    argv[2] = (char *)wifi_interface();
    argv[3] = "set_network";
    argv[4] = idbuf;
    argv[5] = "ssid";
    argv[6] = qssid;
    argv[7] = NULL;
    if (run_cmd(argv, out, sizeof(out)) != 0)
        return -1;
    if (password && password[0]) {
        quote_wpa(qpsk, sizeof(qpsk), password);
        argv[5] = "psk";
        argv[6] = qpsk;
        argv[7] = NULL;
        if (run_cmd(argv, out, sizeof(out)) != 0)
            return -1;
    } else {
        argv[5] = "key_mgmt";
        argv[6] = "NONE";
        argv[7] = NULL;
        if (run_cmd(argv, out, sizeof(out)) != 0)
            return -1;
    }
    argv[3] = "enable_network";
    argv[4] = idbuf;
    argv[5] = NULL;
    (void)run_cmd(argv, out, sizeof(out));
    argv[3] = "select_network";
    argv[4] = idbuf;
    argv[5] = NULL;
    if (run_cmd(argv, out, sizeof(out)) != 0)
        return -1;
    argv[3] = "save_config";
    argv[4] = NULL;
    (void)run_cmd(argv, out, sizeof(out));
    return 0;
}

int wifi_connect(int backend, const char *ssid, const char *password)
{
    char out[2048];
    char *argv[10];
    int argc = 0;

    if (!wifi_backend_available(backend) || !ssid || !ssid[0])
        return -1;
    if (backend == WIFI_BACKEND_WPA_CLI)
        return connect_wpa(ssid, password);
    if (backend == WIFI_BACKEND_IWCTL) {
        char passarg[256];

        argv[argc++] = "iwctl";
        if (password && password[0]) {
            snprintf(passarg, sizeof(passarg), "--passphrase=%s", password);
            argv[argc++] = passarg;
        }
        argv[argc++] = "station";
        argv[argc++] = (char *)wifi_interface();
        argv[argc++] = "connect";
        argv[argc++] = (char *)ssid;
        argv[argc] = NULL;
        return run_cmd(argv, out, sizeof(out)) == 0 ? 0 : -1;
    }
    if (backend == WIFI_BACKEND_NMCLI) {
        argv[argc++] = "nmcli";
        argv[argc++] = "device";
        argv[argc++] = "wifi";
        argv[argc++] = "connect";
        argv[argc++] = (char *)ssid;
        if (password && password[0]) {
            argv[argc++] = "password";
            argv[argc++] = (char *)password;
        }
        argv[argc] = NULL;
        return run_cmd(argv, out, sizeof(out)) == 0 ? 0 : -1;
    }
    return -1;
}
