#ifndef FBDESK_FONT_ZH_CN_H
#define FBDESK_FONT_ZH_CN_H

#include <stdint.h>

/* Return a 16x16, 1-bit glyph (16 rows, 2 bytes per row), or NULL. */
const unsigned char *font_zh_cn_glyph(uint32_t cp);

#endif
