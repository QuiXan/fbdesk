#ifndef FBDESK_INPUT_H
#define FBDESK_INPUT_H

#include <stddef.h>

enum TouchEventType {
    TOUCH_DOWN = 0,
    TOUCH_MOVE,
    TOUCH_UP
};

struct TouchEvent {
    int type;
    int x, y;                /* logical screen coordinates */
};

struct TouchInfo {
    int auto_swap;           /* what the aspect heuristic decided */
    int swap;
    int flip_x, flip_y;
    unsigned xmin, xmax, ymin, ymax;
    int x_range, y_range;
};

#define TOUCH_MAX_SLOTS 16

struct TouchDev {
    int fd;
    char path[64];
    char name[80];
    int sw, sh;
    int has_mt;
    int has_slot;
    int has_tracking;
    int protocol_b;
    struct TouchInfo info;

    /* protocol B state / committed contacts for both protocols */
    struct {
        int active;
        int x, y;
    } slots[TOUCH_MAX_SLOTS];
    int cur_slot;

    /* protocol A frame accumulator */
    struct {
        int active;
        int x, y;
    } frame[TOUCH_MAX_SLOTS];
    int frame_n;
    int cur_has_xy;
    int cur_released;        /* protocol A: tracking id -1 seen for cur */
    int cur_x, cur_y;

    int primary;             /* slot index, -1 = no finger */
    int px, py;              /* last emitted screen point */
};

int touch_open(struct TouchDev *td, const char *forced, int sw, int sh,
               int swap_req, int flip_x, int flip_y, int grab,
               char *err, size_t errlen);
int touch_read(struct TouchDev *td, struct TouchEvent *out, int max);
void touch_close(struct TouchDev *td);

enum PowerKeyEvent {
    POWER_KEY_NONE = 0,
    POWER_KEY_SHORT,
    POWER_KEY_LONG
};

struct PowerKey {
    int fd;
    int grabbed;
    int pressed;
    int long_fired;
    long long press_ms;
    char path[64];
    char name[80];
};

int power_key_open(struct PowerKey *pk, const char *forced, int grab,
                   char *err, size_t errlen);
int power_key_read(struct PowerKey *pk);
int power_key_check_long(struct PowerKey *pk);
int power_key_remaining_ms(const struct PowerKey *pk);
void power_key_close(struct PowerKey *pk);
/* Diagnostic dump of every /dev/input/event* node (used by --scan-input). */
void touch_scan_report(void *out);

#endif
