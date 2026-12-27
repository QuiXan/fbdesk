#include "home.h"
#include "build_config.h"

#include <stddef.h>

static const struct HomeApp home_registry[] = {
#if CONFIG_APP_TERM
    { HOME_APP_TERM, "term", 48, 160, 112 },
#endif
    { HOME_APP_SETTING, "setting", 66, 122, 208 },
    { HOME_APP_CALIB, "calib", 208, 138, 60 },
};

const struct HomeApp *home_apps(int *count)
{
    const int n = (int)(sizeof(home_registry) / sizeof(home_registry[0]));

    if (count)
        *count = n;
    return home_registry;
}

void home_layout(struct Ui *ui)
{
    const struct HomeApp *apps;
    int count, u = ui->u;
    int cols = ui->w > ui->h ? 4 : 3;
    int size = 76 * u;
    int gap = 40 * u;
    int edge = 20 * u;
    int grid_w, x0, y0, row_h, i;

    apps = home_apps(&count);

    while (cols * size + (cols - 1) * gap > ui->w - 2 * edge &&
           size > 40 * u && size > 1) {
        size -= u;
    }
    grid_w = cols * size + (cols - 1) * gap;
    x0 = (ui->w - grid_w) / 2;
    y0 = ui->status_h + (ui->h - ui->status_h) / 4;
    row_h = size + 28 * u + 20 * u;

    for (i = 0; i < count; i++) {
        int row = i / cols;
        int col = i % cols;
        struct Rect *r = &ui->icon_rect[apps[i].id];

        r->x = x0 + col * (size + gap);
        r->y = y0 + row * row_h;
        r->w = size;
        r->h = size + 28 * u;
    }
}

int home_hit(const struct Ui *ui, int x, int y)
{
    const struct HomeApp *apps;
    int count, i;

    apps = home_apps(&count);
    for (i = 0; i < count; i++) {
        int id = apps[i].id;
        const struct Rect *r = &ui->icon_rect[id];
        if (x >= r->x && x < r->x + r->w &&
            y >= r->y && y < r->y + r->h)
            return id;
    }
    return -1;
}
