#define _GNU_SOURCE
#include "pty.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

static const char *pick_shell(char *buf, size_t n)
{
    static const char *const cands[] = {
        "/bin/sh", "/system/bin/sh", "/usr/bin/bash", "/bin/bash", NULL
    };
    const char *env = getenv("FBDESK_SHELL");
    int i;

    if (env && env[0] && access(env, X_OK) == 0) {
        snprintf(buf, n, "%s", env);
        return buf;
    }
    for (i = 0; cands[i]; i++) {
        if (access(cands[i], X_OK) == 0) {
            snprintf(buf, n, "%s", cands[i]);
            return buf;
        }
    }
    return NULL;
}

static void child_reset_signals(void)
{
    struct sigaction sa;
    sigset_t empty;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = SIG_DFL;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGCHLD, &sa, NULL);
    sigaction(SIGPIPE, &sa, NULL);
    sigaction(SIGWINCH, &sa, NULL);
    sigemptyset(&empty);
    sigprocmask(SIG_SETMASK, &empty, NULL);
}

int shell_start(struct Shell *sh, int cols, int rows, char *err, size_t errlen)
{
    char slave[128], path[96];
    int master, slavefd;
    struct winsize ws;
    pid_t pid;

    memset(sh, 0, sizeof(*sh));
    sh->fd = -1;
    if (!pick_shell(path, sizeof(path))) {
        snprintf(err, errlen, "no shell found (tried /bin/sh, /system/bin/sh)");
        return -1;
    }
    snprintf(sh->exe, sizeof(sh->exe), "%s", path);
    master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (master < 0) {
        snprintf(err, errlen, "posix_openpt: %s", strerror(errno));
        return -1;
    }
    if (grantpt(master) != 0 || unlockpt(master) != 0) {
        snprintf(err, errlen, "grantpt/unlockpt: %s", strerror(errno));
        close(master);
        return -1;
    }
    if (ptsname_r(master, slave, sizeof(slave)) != 0) {
        snprintf(err, errlen, "ptsname: %s", strerror(errno));
        close(master);
        return -1;
    }
    memset(&ws, 0, sizeof(ws));
    ws.ws_row = (unsigned short)(rows > 0 ? rows : 24);
    ws.ws_col = (unsigned short)(cols > 0 ? cols : 80);
    ioctl(master, TIOCSWINSZ, &ws);

    pid = fork();
    if (pid < 0) {
        snprintf(err, errlen, "fork: %s", strerror(errno));
        close(master);
        return -1;
    }
    if (pid == 0) {
        const char *base;
        const char *home;
        char homebuf[256];

        close(master);
        child_reset_signals();
        if (setsid() < 0)
            _exit(126);
        slavefd = open(slave, O_RDWR);
        if (slavefd < 0)
            _exit(126);
        ioctl(slavefd, TIOCSCTTY, 0);
        dup2(slavefd, 0);
        dup2(slavefd, 1);
        dup2(slavefd, 2);
        if (slavefd > 2)
            close(slavefd);

        setenv("TERM", "xterm", 1);
        setenv("PATH",
               "/system/bin:/system/xbin:/vendor/bin:/sbin:/bin:/usr/bin:/usr/local/bin",
               1);
        home = getenv("HOME");
        if (!home || !home[0]) {
            if (geteuid() == 0)
                home = "/";
            else {
                snprintf(homebuf, sizeof(homebuf), "/tmp");
                home = homebuf;
            }
            setenv("HOME", home, 1);
        }
        /* Avoid locale-dependent prompts/errors that the bitmap font
         * cannot display; commands can still set their own locale. */
        setenv("LANG", "C", 1);
        setenv("LC_ALL", "C", 1);

        /* A terminal always starts in the user's home directory rather than
         * inheriting wherever fbdesk happened to be launched from. */
        if (chdir(home) != 0)
            dprintf(2, "fbdesk: cd %s: %s\n", home, strerror(errno));

        base = strrchr(path, '/');
        base = base ? base + 1 : path;
        execl(path, base, (char *)NULL);
        dprintf(2, "fbdesk: exec %s: %s\n", path, strerror(errno));
        _exit(127);
    }

    fcntl(master, F_SETFL, fcntl(master, F_GETFL) | O_NONBLOCK);
    fcntl(master, F_SETFD, FD_CLOEXEC);
    sh->fd = master;
    sh->pid = pid;
    sh->running = 1;
    return 0;
}

void shell_resize(struct Shell *sh, int cols, int rows)
{
    struct winsize ws;

    if (!sh->running || sh->fd < 0)
        return;
    memset(&ws, 0, sizeof(ws));
    ws.ws_row = (unsigned short)(rows > 0 ? rows : 1);
    ws.ws_col = (unsigned short)(cols > 0 ? cols : 1);
    ioctl(sh->fd, TIOCSWINSZ, &ws);
}

int shell_write(struct Shell *sh, const void *buf, size_t len)
{
    const char *p = buf;

    if (!sh->running || sh->fd < 0)
        return -1;
    while (len) {
        ssize_t n = write(sh->fd, p, len);
        if (n > 0) {
            p += n;
            len -= (size_t)n;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            /* The pty buffer is nearly full.  Wait briefly rather than
             * dropping keystrokes. */
            fd_set wfds;
            struct timeval tv = { 0, 20000 };
            FD_ZERO(&wfds);
            FD_SET(sh->fd, &wfds);
            if (select(sh->fd + 1, NULL, &wfds, NULL, &tv) <= 0)
                return -1;
        } else {
            return -1;
        }
    }
    return 0;
}

int shell_read(struct Shell *sh, void *buf, size_t len)
{
    ssize_t n;

    if (!sh->running || sh->fd < 0)
        return -1;
    n = read(sh->fd, buf, len);
    if (n > 0)
        return (int)n;
    if (n == 0) {
        sh->running = 0;
        waitpid(sh->pid, NULL, WNOHANG);
        return -1;
    }
    if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
        return 0;
    sh->running = 0;
    waitpid(sh->pid, NULL, WNOHANG);
    return -1;
}

static int shell_has_child(pid_t pid)
{
    DIR *d = opendir("/proc");
    struct dirent *de;
    int found = 0;

    if (!d)
        return 0;
    while ((de = readdir(d)) != NULL) {
        char path[320], buf[512];
        int fd;
        ssize_t n;
        char *rp;
        int ppid;

        if (!isdigit((unsigned char)de->d_name[0]))
            continue;
        snprintf(path, sizeof(path), "/proc/%s/stat", de->d_name);
        fd = open(path, O_RDONLY);
        if (fd < 0)
            continue;
        n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n <= 0)
            continue;
        buf[n] = 0;
        rp = strrchr(buf, ')');
        if (!rp)
            continue;
        if (sscanf(rp + 1, " %*c %d", &ppid) == 1 && ppid == pid) {
            found = 1;
            break;
        }
    }
    closedir(d);
    return found;
}

int shell_busy(const struct Shell *sh)
{
    pid_t fg;

    if (!sh->running || sh->fd < 0)
        return 0;
    fg = tcgetpgrp(sh->fd);
    if (fg > 0 && fg != sh->pid)
        return 1;
    return shell_has_child(sh->pid);
}

void shell_stop(struct Shell *sh)
{
    if (sh->fd >= 0)
        close(sh->fd);
    sh->fd = -1;
    if (sh->running && sh->pid > 0) {
        kill(-sh->pid, SIGHUP);
        kill(sh->pid, SIGHUP);
        waitpid(sh->pid, NULL, WNOHANG);
    }
    sh->running = 0;
    sh->pid = 0;
}
