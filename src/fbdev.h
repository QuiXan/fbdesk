#ifndef FBDESK_FBDEV_H
#define FBDESK_FBDEV_H

#include <stddef.h>
#include <linux/fb.h>

#include "gfx.h"

struct FbDev {
    int fd;
    struct Gfx gfx;          /* back buffer, not the mapped framebuffer */
    uint8_t *map;
    size_t maplen;
    size_t backlen;
    char path[64];
    char id[32];
    int yres_virtual;
    int line_length;
    struct fb_var_screeninfo var;
    int pan_each;            /* vendor drivers (MTK) need a pan per update */
    int blanked;
    int blank_failed;
    int blank_kind;          /* 0=unknown, 1=FBIOBLANK, 2=MTKFB_POWER* */
    int allow_mtk_blank;     /* opt-in: MTK private poweroff breaks touch wake */
    int phys_w, phys_h;      /* full panel, while gfx.w/h is the usable area */
};

int fbdev_open(struct FbDev *fb, const char *forced, char *err, size_t errlen);
/* Restrict the logical UI area inside the physical panel. */
void fbdev_set_area(struct FbDev *fb, int x, int y, int w, int h);
void fbdev_present(struct FbDev *fb);
void fbdev_present_rect(struct FbDev *fb, int x, int y, int w, int h);
void fbdev_clear(struct FbDev *fb);
/* FBIOBLANK: stop/restart the display pipeline (not just the backlight). */
int fbdev_blank(struct FbDev *fb, int blank);
void fbdev_close(struct FbDev *fb);

#endif
