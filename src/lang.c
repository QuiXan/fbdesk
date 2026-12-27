#include "lang.h"
#include "build_config.h"

#include <stddef.h>

#if CONFIG_LANG_ZH_CN
extern const char *lang_zh_cn_tr(const char *en);
extern const unsigned char *font_zh_cn_glyph(uint32_t cp);
#endif

static int current = LANG_EN;

int lang_get(void)
{
    return current;
}

void lang_set(int lang)
{
#if CONFIG_LANG_ZH_CN
    current = lang == LANG_ZH_CN ? LANG_ZH_CN : LANG_EN;
#else
    (void)lang;
    current = LANG_EN;
#endif
}

int lang_can_zh(void)
{
    return CONFIG_LANG_ZH_CN ? 1 : 0;
}

const char *lang_tr(const char *en)
{
    if (!en)
        return "";
#if CONFIG_LANG_ZH_CN
    if (current == LANG_ZH_CN) {
        const char *zh = lang_zh_cn_tr(en);
        if (zh)
            return zh;
    }
#endif
    return en;
}

const unsigned char *lang_font_glyph(uint32_t cp)
{
#if CONFIG_LANG_ZH_CN
    return font_zh_cn_glyph(cp);
#else
    (void)cp;
    return NULL;
#endif
}
