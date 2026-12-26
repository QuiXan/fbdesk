#ifndef FBDESK_CALIB_H
#define FBDESK_CALIB_H

#include "config.h"

/* Full-screen calibration UI: ask the user to draw a large "+" and derive
 * the touchable bounding rectangle from the strokes.  Returns 0 on success
 * (area saved), -1 on failure. */
int calibration_run(const char *fb_path, const char *touch_path,
                    int swap_req, int flip_x, int flip_y, int grab);

#endif
