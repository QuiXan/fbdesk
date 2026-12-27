#ifndef FBDESK_TERMINAL_H
#define FBDESK_TERMINAL_H

#include "ui.h"

/* Terminal state and pty hooks.  ui.c owns the surrounding desktop screens
 * and forwards terminal rendering and touches through this interface. */
void terminal_init(struct Ui *ui);
void terminal_free(struct Ui *ui);
void terminal_calc_geom(struct Ui *ui);
void terminal_resize_all(struct Ui *ui);
void terminal_render(struct Ui *ui, struct Gfx *g);
/* Modal drawn by ui_render() while a running tab awaits close confirmation. */
void terminal_render_tab_close_confirm(struct Ui *ui, struct Gfx *g);
void terminal_open(struct Ui *ui);
void terminal_toggle_keyboard(struct Ui *ui);
void terminal_cursor_reset(struct Ui *ui);
void terminal_cursor_blink_tick(struct Ui *ui);
/* Press key idx of the on-screen keyboard and feed the terminal. */
void terminal_key_press(struct Ui *ui, int idx);
/* Return 1 when the touch belongs to the terminal (or its close-confirm
 * modal) and was handled, 0 when the core UI should handle it. */
int terminal_touch_down(struct Ui *ui, int x, int y);
int terminal_touch_move(struct Ui *ui, int x, int y);
int terminal_touch_up(struct Ui *ui, int x, int y);

#endif
