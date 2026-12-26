#ifndef FBDESK_PTY_H
#define FBDESK_PTY_H

#include <stddef.h>
#include <sys/types.h>

struct Shell {
    int fd;                  /* pty master, -1 when stopped */
    pid_t pid;
    int running;
    char exe[96];
};

int shell_start(struct Shell *sh, int cols, int rows, char *err, size_t errlen);
void shell_resize(struct Shell *sh, int cols, int rows);
int shell_write(struct Shell *sh, const void *buf, size_t len);
/* >0: bytes, 0: would block, -1: EOF/error and the child is gone */
int shell_read(struct Shell *sh, void *buf, size_t len);
/* 1 when the pty has a foreground job or the shell has a child process. */
int shell_busy(const struct Shell *sh);
void shell_stop(struct Shell *sh);

#endif
