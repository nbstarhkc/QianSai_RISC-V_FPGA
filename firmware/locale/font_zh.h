/* Pre-generated WenQuanYi Micro Hei 16x16 glyph tables. See art/fonts/LICENSE-wqy.txt. */
#ifndef FONT_ZH_H
#define FONT_ZH_H
#include <stdint.h>
const char *localize(const char *s);
const uint16_t *zh_glyph(uint32_t codepoint);
void zh_texture_init(void);
const uint32_t *zh_texture(uint32_t codepoint);
#endif
