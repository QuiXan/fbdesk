/* Host-side unit tests for the small VT100/xterm emulator. */
#include "../src/vt.h"

#include <stdio.h>
#include <string.h>

static int g_fail;

static void check(int cond, const char *what)
{
    if (cond) {
        printf("ok   %s\n", what);
    } else {
        printf("FAIL %s\n", what);
        g_fail++;
    }
}

static void feed(struct Vt *vt, const char *s)
{
    vt_feed(vt, (const unsigned char *)s, strlen(s));
}

static char row_text(struct Vt *vt, int row, char *out)
{
    int i;
    for (i = 0; i < vt->cols; i++)
        out[i] = (char)vt->grid[(size_t)row * vt->cols + i].ch;
    out[vt->cols] = 0;
    return out[0];
}

int main(void)
{
    struct Vt vt;
    char buf[64];
    int i;

    vt_init(&vt, 10, 4);
    feed(&vt, "hello\r\nworld");
    check(vt.cx == 5 && vt.cy == 1, "cursor after CRLF text");
    row_text(&vt, 0, buf);
    check(strcmp(buf, "hello     ") == 0, "first line text");
    row_text(&vt, 1, buf);
    check(strcmp(buf, "world     ") == 0, "second line text");

    feed(&vt, "\r\n\x1b[31mX\x1b[0mY");
    check((vt.grid[2 * 10 + 0].attr & 15) == 1 &&
          (vt.grid[2 * 10 + 1].attr & 15) == 7, "SGR red then reset");
    check(vt.grid[2 * 10 + 0].ch == 'X' && vt.grid[2 * 10 + 1].ch == 'Y',
          "characters after SGR");

    feed(&vt, "\x1b[2J\x1b[H");
    row_text(&vt, 0, buf);
    check(strcmp(buf, "          ") == 0 && vt.cx == 0 && vt.cy == 0,
          "erase screen + home");

    for (i = 1; i <= 6; i++) {
        if (i > 1)
            feed(&vt, "\r\n");
        feed(&vt, "line");
    }
    check(vt.hist_count >= 2, "scrolling pushes lines into history");
    row_text(&vt, 3, buf);
    check(strncmp(buf, "line", 4) == 0, "last screen row follows scroll");

    feed(&vt, "\x1b[2;3r\x1b[2;1H\x1b[1L");
    check(vt.top == 1 && vt.bot == 2, "scroll region set");

    vt_reset(&vt);
    feed(&vt, "1234567890A");
    check(vt.cy == 1 && vt.grid[10].ch == 'A', "automatic wrap");

    vt_reset(&vt);
    feed(&vt, "\xe4\xb8\xad");
    check(vt.cx == 1 && vt.grid[0].ch == '?', "UTF-8 codepoint becomes one '?'");

    vt_reset(&vt);
    feed(&vt, "\x1b[?25l");
    check(vt.cursor_visible == 0, "hide cursor");
    feed(&vt, "\x1b[?25h");
    check(vt.cursor_visible == 1, "show cursor");

    /* shrink from 4 rows to 2 while the cursor is at the bottom */
    vt_reset(&vt);
    feed(&vt, "a\r\nb\r\nc\r\nd");
    vt_resize(&vt, 10, 2);
    row_text(&vt, 1, buf);
    check(vt.rows == 2 && vt.cy == 1 && vt.grid[10].ch == 'd',
          "shrink keeps cursor visible");
    vt_resize(&vt, 10, 4);
    check(vt.rows == 4 && vt.grid[0].ch == 'c' && vt.grid[10].ch == 'd' &&
          vt.grid[20].ch == ' ',
          "grow keeps content and appends blank rows");

    vt_free(&vt);
    printf("%s (%d failures)\n", g_fail ? "FAILED" : "PASS", g_fail);
    return g_fail ? 1 : 0;
}
