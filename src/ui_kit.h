#ifndef FBDESK_UI_KIT_H
#define FBDESK_UI_KIT_H

#include "ui.h"

/* Shared widgets used by the desktop and by apps.  They all draw from the
 * active fb_theme palette so new screens stay visually consistent. */
void ui_kit_header(struct Ui *ui, struct Gfx *g, const char *title,
                   int kb_toggle);
void ui_kit_button(struct Ui *ui, struct Gfx *g, const struct Rect *r,
                   const char *label, int lit);
void ui_kit_card(struct Ui *ui, struct Gfx *g, const struct Rect *r,
                 int active);
void ui_kit_switch(struct Ui *ui, struct Gfx *g, int sx, int sy,
                   int sw, int sh, int on);
void ui_kit_slider(struct Gfx *g, int x, int y, int w, int th,
                   int fillw, int knob_x, int u, uint32_t handle);
void ui_kit_power_button(struct Ui *ui, struct Gfx *g, const struct Rect *r,
                         const char *label, int disabled, int accent,
                         int selected);
void ui_kit_power_button_square(struct Ui *ui, struct Gfx *g,
                                const struct Rect *r, const char *label,
                                int disabled, int style, int selected);

#endif
