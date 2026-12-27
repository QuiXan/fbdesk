#ifndef FBDESK_KEYBOARD_H
#define FBDESK_KEYBOARD_H

#include "ui.h"

/* Callback used to deliver the bytes produced by a key press.  The keyboard
 * never touches the terminal or the pty directly. */
typedef void (*KeyboardSink)(void *ctx, const char *bytes, size_t len);

enum KeyboardResult {
    KB_RESULT_NONE = 0,   /* modifier or page key: only keyboard state changed */
    KB_RESULT_INPUT,      /* normal key: bytes were passed to the sink */
    KB_RESULT_ENTER       /* Enter: bytes were passed to the sink */
};

/* Recompute key_rects from the current page and layout. */
void keyboard_layout(struct Ui *ui);
/* Draw the keyboard area for the current dirty clip (and drop key_rects when
 * the keyboard is hidden). */
void keyboard_render(struct Ui *ui, struct Gfx *g);
/* Index of the key rectangle containing (x, y), or -1. */
int keyboard_key_at(const struct Ui *ui, int x, int y);
/* Press key idx.  Modifier and page keys only change keyboard state and return
 * KB_RESULT_NONE without calling sink.  Other keys pass their bytes to sink
 * and clear the modifiers.  KB_RESULT_ENTER tells the caller the key was Enter
 * (used to restart a stopped shell); all other input returns KB_RESULT_INPUT. */
int keyboard_press(struct Ui *ui, int idx, KeyboardSink sink, void *ctx);

#endif
