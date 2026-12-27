#ifndef FBDESK_LANG_H
#define FBDESK_LANG_H

#include <stdint.h>

enum {
    LANG_EN = 0,
    LANG_ZH_CN = 1
};

#define T(s) lang_tr(s)

int lang_get(void);
void lang_set(int lang);
int lang_can_zh(void);
const char *lang_tr(const char *en);
const unsigned char *lang_font_glyph(uint32_t cp);

#endif
