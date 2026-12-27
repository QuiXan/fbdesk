#define _GNU_SOURCE
#include "fbdev.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

/* MTK's actual Hermes fbdev driver (mt6795/videox/mtkfb.c) does not
 * implement fb_blank, but exposes these private power ioctls. */
#ifndef MTKFB_POWERON
#define MTKFB_POWERON  _IO('O', 12)
#endif
#ifndef MTKFB_POWEROFF
#define MTKFB_POWEROFF _IO('O', 13)
#endif

static int mtkfb_power_ioctl(int fd, int blank);

static int try_open(struct FbDev *fb, const char *path, char *err, size_t errlen)
{
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    size_t need;
    size_t backlen;
    int fd;
    uint8_t *map, *back;

    fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        snprintf(err, errlen, "%s: %s", path, strerror(errno));
        return -1;
    }
    memset(&var, 0, sizeof(var));
    memset(&fix, 0, sizeof(fix));
    if (ioctl(fd, FBIOGET_VSCREENINFO, &var) != 0 ||
        ioctl(fd, FBIOGET_FSCREENINFO, &fix) != 0) {
        snprintf(err, errlen, "%s: FBIOGET_VSCREENINFO/FSCREENINFO: %s",
                 path, strerror(errno));
        close(fd);
        return -1;
    }
    if (var.xres == 0 || var.yres == 0 || var.xres > 8192 || var.yres > 8192 ||
        var.bits_per_pixel < 16 || var.bits_per_pixel > 32) {
        snprintf(err, errlen, "%s: unsupported geometry %ux%u@%ubpp",
                 path, var.xres, var.yres, var.bits_per_pixel);
        close(fd);
        return -1;
    }
    if (var.red.length == 0 || var.green.length == 0 || var.blue.length == 0) {
        snprintf(err, errlen, "%s: framebuffer has no RGB bitfields", path);
        close(fd);
        return -1;
    }

    need = (size_t)fix.line_length * var.yres_virtual;
    if (need == 0)
        need = (size_t)var.xres * var.yres * (var.bits_per_pixel / 8);
    if (fix.smem_len && fix.smem_len < need)
        need = fix.smem_len;
    map = mmap(NULL, need, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) {
        snprintf(err, errlen, "%s: mmap(%zu): %s", path, need, strerror(errno));
        close(fd);
        return -1;
    }
    backlen = (size_t)fix.line_length * var.yres;
    back = calloc(1, backlen);
    if (!back) {
        snprintf(err, errlen, "%s: out of memory for back buffer", path);
        munmap(map, need);
        close(fd);
        return -1;
    }

    memset(fb, 0, sizeof(*fb));
    fb->fd = fd;
    fb->map = map;
    fb->maplen = need;
    fb->backlen = backlen;
    snprintf(fb->path, sizeof(fb->path), "%s", path);
    snprintf(fb->id, sizeof(fb->id), "%.31s", fix.id);
    fb->yres_virtual = var.yres_virtual;
    fb->line_length = fix.line_length;
    fb->var = var;
    /* MediaTek's mtkfb ignores the first FBIOPAN_DISPLAY after boot and
     * only triggers the display pipeline when pan_display is called.
     * With a single pan at open, later drawing into the mmap'ed buffer
     * can stay invisible on the panel even though /dev/fb0 reads back
     * the new picture.  Pan after every present for those drivers. */
    /* Huawei's hisi_fb also needs a pan after a blank/unblank cycle:
     * hisifb_backlight_cancel() clears bl_updated and the backlight is only
     * re-applied from the pan_display -> bl_update path. */
    fb->pan_each = strstr(fix.id, "mtk") != NULL ||
                   strstr(fix.id, "hisi") != NULL;
    {
        const char *pan_env = getenv("FBDESK_PAN_EACH");
        if (pan_env)
            fb->pan_each = atoi(pan_env) != 0;
    }
    fb->gfx.pixels = back;
    fb->gfx.w = var.xres;
    fb->gfx.h = var.yres;
    fb->gfx.stride = fix.line_length;
    fb->gfx.bpp = var.bits_per_pixel;
    fb->gfx.r_off = var.red.offset;
    fb->gfx.r_len = var.red.length;
    fb->gfx.g_off = var.green.offset;
    fb->gfx.g_len = var.green.length;
    fb->gfx.b_off = var.blue.offset;
    fb->gfx.b_len = var.blue.length;
    fb->gfx.a_off = var.transp.offset;
    fb->gfx.a_len = var.transp.length;
    fb->gfx.origin_x = 0;
    fb->gfx.origin_y = 0;
    fb->phys_w = var.xres;
    fb->phys_h = var.yres;
    gfx_set_clip(&fb->gfx, 0, 0, var.xres, var.yres);

    /* Wake the panel and let the display controller latch our buffer.
     * Hisilicon DSS needs this first pan even after every later write to
     * the mmap'ed memory is scanned out live.  Errors are harmless on
     * drivers that do not implement these ioctls. */
    if (ioctl(fd, FBIOBLANK, FB_BLANK_UNBLANK) != 0 &&
        strstr(fix.id, "mtk"))
        (void)mtkfb_power_ioctl(fd, 0);
    var.xoffset = 0;
    var.yoffset = 0;
    ioctl(fd, FBIOPAN_DISPLAY, &var);
    return 0;
}

int fbdev_open(struct FbDev *fb, const char *forced, char *err, size_t errlen)
{
    const char *env = getenv("FBDESK_FB");
    const char *cands[8];
    int n = 0, i;
    char lasterr[256] = "no framebuffer device found";
    char firsterr[256] = "";

    memset(fb, 0, sizeof(*fb));
    fb->fd = -1;
    if (forced && forced[0]) {
        if (try_open(fb, forced, err, errlen) != 0)
            return -1;
        return 0;
    }
    if (env && env[0])
        cands[n++] = env;
    cands[n++] = "/dev/fb0";
    cands[n++] = "/dev/graphics/fb0";
    cands[n++] = "/dev/fb/0";
    cands[n++] = "/dev/fb1";
    cands[n++] = "/dev/graphics/fb1";
    for (i = 0; i < n; i++) {
        int j;
        for (j = 0; j < i; j++)
            if (strcmp(cands[i], cands[j]) == 0)
                break;
        if (j != i)
            continue;
        if (try_open(fb, cands[i], lasterr, sizeof(lasterr)) == 0)
            return 0;
        if (!firsterr[0])
            snprintf(firsterr, sizeof(firsterr), "%s", lasterr);
    }
    snprintf(err, errlen,
             "no usable framebuffer; tried /dev/fb0, /dev/graphics/fb0, "
             "/dev/fb/0, /dev/fb1, /dev/graphics/fb1 (first error: %s)",
             firsterr[0] ? firsterr : lasterr);
    return -1;
}

void fbdev_set_area(struct FbDev *fb, int x, int y, int w, int h)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > fb->phys_w)
        w = fb->phys_w - x;
    if (y + h > fb->phys_h)
        h = fb->phys_h - y;
    if (w < 1 || h < 1) {
        x = y = 0;
        w = fb->phys_w;
        h = fb->phys_h;
    }
    fb->gfx.origin_x = x;
    fb->gfx.origin_y = y;
    fb->gfx.w = w;
    fb->gfx.h = h;
    gfx_set_clip(&fb->gfx, 0, 0, w, h);
}

void fbdev_present_rect(struct FbDev *fb, int x, int y, int w, int h)
{
    int yy, ox = fb->gfx.origin_x, oy = fb->gfx.origin_y;
    size_t row;
    int bpp = fb->gfx.bpp >> 3;

    if (fb->fd < 0 || !fb->gfx.pixels || !fb->map || bpp <= 0)
        return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > fb->gfx.w)
        w = fb->gfx.w - x;
    if (y + h > fb->gfx.h)
        h = fb->gfx.h - y;
    if (w <= 0 || h <= 0)
        return;
    row = (size_t)w * bpp;
    for (yy = y; yy < y + h; yy++) {
        memcpy(fb->map + (size_t)(yy + oy) * fb->gfx.stride +
                   (size_t)(x + ox) * bpp,
               fb->gfx.pixels + (size_t)(yy + oy) * fb->gfx.stride +
                   (size_t)(x + ox) * bpp,
               row);
    }
    if (fb->pan_each) {
        fb->var.xoffset = 0;
        fb->var.yoffset = 0;
        ioctl(fb->fd, FBIOPAN_DISPLAY, &fb->var);
    }
}

void fbdev_present(struct FbDev *fb)
{
    fbdev_present_rect(fb, 0, 0, fb->gfx.w, fb->gfx.h);
}

static int mtkfb_power_ioctl(int fd, int blank)
{
    return ioctl(fd, blank ? MTKFB_POWEROFF : MTKFB_POWERON, 0);
}

int fbdev_blank(struct FbDev *fb, int blank)
{
    int mode;

    blank = blank ? 1 : 0;
    if (fb->fd < 0)
        return -1;
    if (fb->blanked == blank)
        return 0;
    if (fb->blank_failed)
        return -1;
    mode = blank ? FB_BLANK_POWERDOWN : FB_BLANK_UNBLANK;
    if (fb->blank_kind == 0) {
        if (ioctl(fb->fd, FBIOBLANK, mode) == 0) {
            fb->blank_kind = 1;
        } else if (strstr(fb->id, "mtk") && fb->allow_mtk_blank &&
                   mtkfb_power_ioctl(fb->fd, blank) == 0) {
            fb->blank_kind = 2;
        } else {
            fb->blank_failed = 1;
            return -1;
        }
    } else if (fb->blank_kind == 1) {
        if (ioctl(fb->fd, FBIOBLANK, mode) != 0) {
            fb->blank_failed = 1;
            return -1;
        }
    } else if (fb->blank_kind == 2) {
        if (mtkfb_power_ioctl(fb->fd, blank) != 0) {
            fb->blank_failed = 1;
            return -1;
        }
    } else {
        fb->blank_failed = 1;
        return -1;
    }
    fb->blanked = blank;
    return 0;
}

void fbdev_clear(struct FbDev *fb)
{
    uint32_t black;
    int ow, oh, ox, oy;

    if (fb->fd < 0 || !fb->gfx.pixels)
        return;
    /* Temporarily view the full physical panel, including any dead area
     * left outside the calibrated touch rectangle. */
    ow = fb->gfx.w;
    oh = fb->gfx.h;
    ox = fb->gfx.origin_x;
    oy = fb->gfx.origin_y;
    fb->gfx.w = fb->phys_w;
    fb->gfx.h = fb->phys_h;
    fb->gfx.origin_x = 0;
    fb->gfx.origin_y = 0;
    gfx_set_clip(&fb->gfx, 0, 0, fb->phys_w, fb->phys_h);
    black = gfx_rgb(&fb->gfx, 0, 0, 0);
    gfx_fill(&fb->gfx, 0, 0, fb->phys_w, fb->phys_h, black);
    fbdev_present(fb);
    fb->gfx.w = ow;
    fb->gfx.h = oh;
    fb->gfx.origin_x = ox;
    fb->gfx.origin_y = oy;
    gfx_set_clip(&fb->gfx, 0, 0, ow, oh);
}

void fbdev_close(struct FbDev *fb)
{
    if (fb->fd >= 0 && fb->blanked)
        (void)fbdev_blank(fb, 0);
    free(fb->gfx.pixels);
    if (fb->map && fb->map != MAP_FAILED)
        munmap(fb->map, fb->maplen);
    if (fb->fd >= 0)
        close(fb->fd);
    memset(fb, 0, sizeof(*fb));
    fb->fd = -1;
}
