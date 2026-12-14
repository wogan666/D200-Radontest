#!/usr/bin/env python3
"""Generate an 8x16 ASCII bitmap font C table for the ST7735S UI.

Source glyphs are rasterised from a real TrueType font (DejaVu Sans Mono),
so the table is reproducible instead of hand-written.

Usage:
    python3 tools/gen_font.py Driver/font8x16.c
"""

import sys
from PIL import Image, ImageDraw, ImageFont

FONT_PATH = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf"
FONT_SIZE = 14
CELL_W, CELL_H = 8, 16
BASELINE = 12
FIRST_CHAR, LAST_CHAR = 0x20, 0x7E
THRESHOLD = 96

# ---- 数字与上屏字母/符号使用手工设计的方形直线风格，覆盖 TrueType 渲染 ----
# 七段式结构、2px 笔画（竖笔 x1-2/x5-6、横笔 2 行高）、直角转折、7 为 2px 斜带，
# 占满 16 行高。字母：H/B 全高 16 行（B 中部右缘留缺口与 8 区分），
# 小写 e/g/m/q x 高 2..13、降部到 15，m 用满 8 列三竖，/ 收窄到 x2..6
# 避免与后面的 m 相碰。与 Driver/font8x16.c 对应数组一致，改动需两边同步。
def _seg_h(y0, y1, x0, x1):
    """生成水平笔画覆盖的像素坐标集合：y0..y1 行、x0..x1 列，供手工字形点集拼装。"""
    return {(x, y) for y in range(y0, y1 + 1) for x in range(x0, x1 + 1)}

def _seg_v(x0, x1, y0, y1):
    """生成竖直笔画覆盖的像素坐标集合：x0..x1 列、y0..y1 行，供手工字形点集拼装。"""
    return {(x, y) for x in range(x0, x1 + 1) for y in range(y0, y1 + 1)}

_TOP = _seg_h(0, 1, 1, 6); _BOT = _seg_h(14, 15, 1, 6); _MID = _seg_h(7, 8, 1, 6)
_UL = _seg_v(1, 2, 0, 8); _UR = _seg_v(5, 6, 0, 8)
_LL = _seg_v(1, 2, 7, 15); _LR = _seg_v(5, 6, 7, 15)
_FL = _seg_v(1, 2, 0, 15); _FR = _seg_v(5, 6, 0, 15)
_DIAG7 = set()
for _y0, _y1, _x0, _x1 in [(2, 4, 5, 6), (5, 7, 4, 5), (8, 10, 3, 4),
                           (11, 13, 2, 3), (14, 15, 1, 2)]:
    _DIAG7 |= _seg_v(_x0, _x1, _y0, _y1)

CUSTOM_DIGITS = {
    '0': _TOP | _BOT | _FL | _FR,
    # 1：上横往左伸（x2..4，比下横短 1 列）+ 居中竖杆（x3..4）
    #    + 下横全宽（x1..6）且正中托住竖杆
    '1': _seg_h(0, 1, 2, 4) | _seg_v(3, 4, 2, 13) | _seg_h(14, 15, 1, 6),
    '2': _TOP | _UR | _MID | _LL | _BOT,
    '3': _TOP | _FR | _MID | _BOT,
    '4': _UL | _MID | _FR,
    '5': _TOP | _UL | _MID | _LR | _BOT,
    '6': _TOP | _FL | _MID | _LR | _BOT,
    '7': _TOP | _DIAG7,
    '8': _TOP | _MID | _BOT | _FL | _FR,
    '9': _TOP | _UL | _FR | _MID | _BOT,
}

# ---- 上屏字母/符号：与数字同风格（2px 直角/圆角、满高 16 行）。
#      必须覆盖 UI 所有上屏字符（见 APP/ui.c）：否则 pCi/L 等单位会
#      退到 DejaVu 渲染（只有 9~10 行高），与 Bq/m³ 大小不一致。
#      无 TTF 的环境也能完整生成 —— 非 CUSTOM 字符输出全 0 并告警。/ 收窄
#      到 x2..6 避免与后面的 m 相碰。
CUSTOM_LETTERS = {
    # B：全高、正常字形（右侧两个弧形碗外凸 x5..6、收腰 x4..5，不越过 x6，
    #    与后面的 q 保持 2px 空隙）
    'B': (_seg_h(0, 0, 1, 5) | _seg_h(15, 15, 1, 5)    # 顶/底横
          | _seg_h(7, 8, 1, 5)                         # 中腰
          | _seg_v(0, 1, 1, 14)                        # 左竖
          | _seg_h(1, 1, 4, 5) | _seg_h(6, 6, 4, 5)    # 上碗收口
          | _seg_h(9, 9, 4, 5) | _seg_h(14, 14, 4, 5)  # 下碗收口
          | _seg_v(5, 6, 2, 5) | _seg_v(5, 6, 10, 13)),# 右侧弧形凸起
    'H': _seg_v(1, 2, 0, 15) | _seg_v(5, 6, 0, 15) | _seg_h(7, 8, 1, 6),
    # C：满高开口（左竖 + 顶/底横 + 右侧上下短钩）
    'C': (_seg_h(0, 1, 1, 6) | _seg_h(14, 15, 1, 6)
          | _seg_v(1, 2, 0, 15)
          | _seg_v(5, 6, 2, 3) | _seg_v(5, 6, 12, 13)),
    # E：左竖 + 顶/中/底三横（测试图案 "D200-BLE" 用）
    'E': (_seg_v(1, 2, 0, 15) | _seg_h(0, 1, 1, 6)
          | _seg_h(7, 8, 1, 5) | _seg_h(14, 15, 1, 6)),
    # L：满高左竖 + 底横
    'L': _seg_v(1, 2, 0, 15) | _seg_h(14, 15, 1, 6),
    # P：满高左竖 + 顶横 + 上碗右竖 + 中横（用于单位 PCi/L，与 C/L 同高）
    'P': (_seg_v(1, 2, 0, 15) | _seg_h(0, 1, 1, 6)
          | _seg_v(5, 6, 2, 7) | _seg_h(7, 8, 1, 6)),
    # A：满高（顶横 + 双竖 + 中横，直筒形）
    'A': (_seg_h(0, 1, 2, 5) | _seg_v(1, 2, 0, 15)
          | _seg_v(5, 6, 0, 15) | _seg_h(7, 8, 1, 6)),
    # I：中竖 + 上下衬线
    'I': (_seg_v(3, 4, 0, 15) | _seg_h(0, 1, 1, 6) | _seg_h(14, 15, 1, 6)),
    # D：左竖 + 顶/底横 + 右侧满高竖（直角风格）
    'D': (_seg_v(1, 2, 0, 15) | _seg_h(0, 1, 1, 4) | _seg_h(14, 15, 1, 4)
          | _seg_v(5, 6, 0, 15)),
    # X：两条 2px 对角带
    'X': (_seg_v(1, 2, 0, 2) | _seg_v(2, 3, 3, 6) | _seg_v(3, 4, 7, 8)
          | _seg_v(4, 5, 9, 12) | _seg_v(5, 6, 13, 15)
          | _seg_v(5, 6, 0, 2) | _seg_v(4, 5, 3, 6)
          | _seg_v(2, 3, 9, 12) | _seg_v(1, 2, 13, 15)),
    # Y：上两斜收拢 + 中竖
    'Y': (_seg_v(1, 2, 0, 4) | _seg_v(5, 6, 0, 4)
          | _seg_v(2, 3, 4, 6) | _seg_v(4, 5, 4, 6)
          | _seg_v(3, 4, 6, 15)),
    # Z：顶横 + 斜带（7 的镜像）+ 底横
    'Z': (_seg_h(0, 1, 1, 6) | _seg_h(14, 15, 1, 6)
          | _seg_v(5, 6, 2, 4) | _seg_v(4, 5, 5, 7) | _seg_v(3, 4, 8, 10)
          | _seg_v(2, 3, 11, 13)),
    # %：斜带（同 /）+ 左上/右下两个 2x3 实心点
    '%': (_seg_v(5, 6, 0, 3) | _seg_v(4, 5, 4, 7)
          | _seg_v(3, 4, 8, 11) | _seg_v(2, 3, 12, 15)
          | _seg_v(1, 2, 1, 3) | _seg_v(5, 6, 12, 14)),
    'e': (_seg_h(2, 3, 1, 6) | _seg_v(1, 2, 2, 13) | _seg_h(7, 8, 1, 6)
          | _seg_h(12, 13, 1, 6) | _seg_v(5, 6, 2, 13)),
    # g：圆角碗（碗底两行收圆）+ 右竖降部 + 底钩
    'g': (_seg_h(2, 2, 3, 4) | _seg_h(3, 3, 2, 5) | _seg_v(1, 2, 4, 9)
          | _seg_v(5, 6, 4, 9) | _seg_h(10, 10, 2, 6) | _seg_h(11, 11, 3, 6)
          | _seg_v(5, 6, 12, 13) | _seg_h(14, 14, 2, 6) | _seg_h(15, 15, 1, 6)),
    'm': (_seg_h(2, 2, 2, 5) | _seg_h(3, 3, 1, 6) | _seg_v(0, 1, 4, 15)
          | _seg_v(3, 4, 4, 15) | _seg_v(6, 7, 4, 15)),
    # p：q 的镜像（圆角碗 + 左竖降部），用于单位 pCi/L
    'p': (_seg_h(2, 2, 3, 4) | _seg_h(3, 3, 2, 5) | _seg_v(1, 2, 4, 15)
          | _seg_v(5, 6, 4, 11) | _seg_h(12, 12, 1, 5) | _seg_h(13, 13, 1, 4)),
    'q': (_seg_h(2, 2, 3, 4) | _seg_h(3, 3, 2, 5) | _seg_v(1, 2, 4, 11)
          | _seg_v(5, 6, 4, 11) | _seg_h(12, 12, 2, 6) | _seg_h(13, 13, 3, 6)
          | _seg_v(5, 6, 12, 15)),
    # i：点 + 2px 竖杆（底与基线 y15 平齐），用于单位 pCi/L
    'i': (_seg_v(3, 4, 0, 1) | _seg_v(3, 4, 4, 15)),
    '/': (_seg_v(5, 6, 0, 3) | _seg_v(4, 5, 4, 7)
          | _seg_v(3, 4, 8, 11) | _seg_v(2, 3, 12, 15)),
    '-': _seg_h(7, 8, 2, 5),
    '.': _seg_v(4, 5, 13, 15),
    ' ': set(),
}

CUSTOM_GLYPHS = {**CUSTOM_DIGITS, **CUSTOM_LETTERS}


def custom_glyph_rows(ch):
    """把手工字形 ch 的点集转成 16 行位图，每行 1 字节（MSB 为最左像素）。"""
    pts = CUSTOM_GLYPHS[ch]
    return [sum(1 << (CELL_W - 1 - x) for x in range(CELL_W) if (x, y) in pts)
            for y in range(CELL_H)]


def render_glyph(font, ch):
    """用 TrueType 字体渲染字符 ch 并按 THRESHOLD 二值化，返回 8x16 的 16 行位图字节列表。"""
    img = Image.new("L", (CELL_W, CELL_H), 0)
    draw = ImageDraw.Draw(img)
    draw.text((0, BASELINE), ch, fill=255, font=font, anchor="ls")
    px = img.load()
    rows = []
    for y in range(CELL_H):
        byte = 0
        for x in range(CELL_W):
            if px[x, y] >= THRESHOLD:
                byte |= 1 << (CELL_W - 1 - x)
        rows.append(byte)
    return rows


def main(out_path):
    """命令行入口：遍历 0x20~0x7E，优先取手工字形、否则用 TTF 渲染，写出 font8x16 C 数组到 out_path。"""
    font = None
    missing = []
    glyphs = []
    for code in range(FIRST_CHAR, LAST_CHAR + 1):
        ch = chr(code)
        if ch in CUSTOM_GLYPHS:
            glyphs.append((code, custom_glyph_rows(ch)))
            continue
        if font is None:
            try:
                font = ImageFont.truetype(FONT_PATH, FONT_SIZE)
            except Exception as e:
                font = False       # 本机无 TTF：不再重试
        if font:
            glyphs.append((code, render_glyph(font, ch)))
        else:
            missing.append(ch)
            glyphs.append((code, [0] * CELL_H))

    with open(out_path, "w") as f:
        f.write("/* Auto-generated by tools/gen_font.py - do not edit.\n")
        f.write(" * %d ASCII glyphs, %dx%d cells, rasterised from %s @ %dpx.\n"
                " * UI 上屏字符必须全部在 CUSTOM_GLYPHS 里（满高手工字形），\n"
                " * 否则会退到 TTF 渲染（偏矮）或全 0。\n */\n\n"
                % (len(glyphs), CELL_W, CELL_H, FONT_PATH.split("/")[-1], FONT_SIZE))
        f.write("#include \"font8x16.h\"\n\n")
        f.write("const uint8_t font8x16[FONT_GLYPH_COUNT][FONT_GLYPH_HEIGHT] = {\n")
        for code, rows in glyphs:
            label = "space" if code == 0x20 else chr(code)
            f.write("    /* 0x%02X %-5s */ {%s},\n"
                    % (code, label, ",".join("0x%02X" % b for b in rows)))
        f.write("};\n")

    print("wrote %s (%d glyphs)" % (out_path, len(glyphs)))
    if missing:
        print("WARNING: no TTF, %d glyphs rendered blank: %s"
              % (len(missing), "".join(missing)))


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "Driver/font8x16.c")
