/********************************** (C) COPYRIGHT *******************************
 * File Name          : font8x16.h
 * Description        : 8x16 ASCII bitmap font, see tools/gen_font.py
 *******************************************************************************/

#ifndef __FONT8X16_H
#define __FONT8X16_H

#include <stdint.h>

#define FONT_FIRST_CHAR     0x20
#define FONT_LAST_CHAR      0x7E
#define FONT_GLYPH_COUNT    (FONT_LAST_CHAR - FONT_FIRST_CHAR + 1)
#define FONT_GLYPH_WIDTH    8
#define FONT_GLYPH_HEIGHT   16

/* One row per byte, bit7 = left-most pixel. */
extern const uint8_t font8x16[FONT_GLYPH_COUNT][FONT_GLYPH_HEIGHT];

/* ---- ASCII 字库之外的自定义字形（科学计数法 "×10⁻¹¹" 用） ---- */
extern const uint8_t glyph_times8x16[16];   /* 乘号 ×，8x16 全高 */
extern const uint8_t glyph_sup4x7[11][7];   /* 上标 0-9 与负号，4x7 贴顶 */

#endif
