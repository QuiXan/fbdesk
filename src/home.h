#ifndef FBDESK_HOME_H
#define FBDESK_HOME_H

#include "ui.h"

#define HOME_APP_TERM 0
#define HOME_APP_SETTING 1
#define HOME_APP_CALIB 2
#define HOME_MAX_APPS 3

struct HomeApp {
    int id;
    const char *label;
    int r, g, b;
};

/* Enabled home apps in display order.  The returned array is static and
 * must not be freed. */
const struct HomeApp *home_apps(int *count);

/* Fill ui->icon_rect[] for the enabled apps.  The last row is left-aligned
 * inside the grid; no special per-row centering. */
void home_layout(struct Ui *ui);

/* Return the app id under (x,y), or -1. */
int home_hit(const struct Ui *ui, int x, int y);

#endif
