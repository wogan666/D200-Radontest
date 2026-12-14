#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""生成 RN 图标 22x22 的 2bit 抗锯齿掩膜（无圆圈，细长大字母版）。

风格：无圆环，RN 字母与顶栏文字（4H / Bq/m³ 等 8x16 字体 @ y=3，字面
     占 y3..18）严格同高同位：字高 16px，落在图标第 3..18 行。
     细笔画，透明背景，边缘有灰阶过渡。

实现（8 倍超采样，176x176 画布上用真实几何图形绘制）：
  1) 字母：1.5px 细笔画（矩形笔画 + 真斜线），
     16px 字高下 1.5px 笔画主体覆盖率高，量化后为实色，
     仅边缘 1px 灰阶过渡 —— 细但不糊。
  2) 8x8 面积平均降采样回 22x22，覆盖率量化为 4 级（2bit），
     阈值偏"实"：>=0.70 直接顶档，尽量少出中间灰。

输出 bmp_rn_logo[132]（每行 6 字节，MSB 在前，每字节 4 像素），
用 ui_draw_pic_aa() 绘制 —— 和蓝牙图标 bmp_bt_aa 完全同一条通道。

用法: python gen_rn_icon.py
"""
from PIL import Image, ImageDraw

W = H = 22
SS = 8                          # 超采样倍数
S = W * SS                      # 176

LW = 1.5 * SS                   # 字母笔画宽度 1.5px


def build_canvas():
    """在 176x176（8 倍超采样）灰度画布上绘制 RN 字母并清除首尾各 3 行，返回待降采样图像。"""
    img = Image.new("L", (S, S), 0)
    dr = ImageDraw.Draw(img)

    def rect(x0, y0, x1, y1):
        dr.rectangle([x0 * SS, y0 * SS, x1 * SS - 1, y1 * SS - 1], fill=255)

    def line(x0, y0, x1, y1, w=LW):
        dr.line([x0 * SS, y0 * SS, x1 * SS, y1 * SS], fill=255, width=int(w))

    # ---- R（x 2..10，y 3..18，字高 16px，笔画 1.5px）----
    rect(2, 3, 3.5, 19)             # 左竖
    rect(2, 3, 10, 4.5)             # 顶横
    rect(8.5, 3, 10, 9)             # 碗右竖
    rect(2, 7.5, 10, 9)             # 碗底/中横
    line(5.5, 9, 9.5, 19)           # 侧腿斜线

    # ---- N（x 12..20，y 3..18，笔画 1.5px）----
    rect(12, 3, 13.5, 19)           # 左竖
    rect(18.5, 3, 20, 19)           # 右竖
    line(13.5, 3, 18.5, 19)         # 对角斜线

    # 字母严格落在第 3..18 行：清除 0..2 / 19..21 行（各 3 个像素行的
    # 超采样范围），斜线端点与 4H 文字的平顶/平底一致
    px = img.load()
    for x in range(S):
        for k in range(3 * SS):
            px[x, k] = 0
            px[x, S - 1 - k] = 0

    return img


def downsample(img):
    """8x8 面积平均 -> 22x22 覆盖率 [0..1]"""
    px = img.load()
    cov = [[0.0] * W for _ in range(H)]
    for y in range(H):
        for x in range(W):
            acc = 0
            for sy in range(SS):
                for sx in range(SS):
                    acc += px[x * SS + sx, y * SS + sy]
            cov[y][x] = acc / (SS * SS)
    return cov


def quant(c):
    """覆盖率 -> 2bit。阈值偏"实"：笔画主体必须到顶档，
    中间灰只留给边缘 1px 过渡，避免整体发糊。"""
    return 3 if c >= 0.70 else (2 if c >= 0.40 else (1 if c >= 0.15 else 0))


def pack2bpp(levels):
    """每行 6 字节（22px * 2bit = 44bit），MSB 在前，共 132 字节"""
    out = []
    for y in range(H):
        bs = [0] * 6
        for x in range(W):
            bs[x >> 2] |= levels[y][x] << (6 - (x & 3) * 2)
        out += bs
    return out


GLYPH = " .:-=+*#%@"
LEVEL = [0, 1, 2, 3, 3, 3, 3, 3, 3, 3, 3]


def show(levels):
    """把 22x22 的 2bit 电平网格按 GLYPH/LEVEL 映射成 ASCII 字符逐行打印预览。"""
    for y in range(H):
        print("".join(GLYPH[LEVEL[v]] for v in levels[y]))


def c_array(name, out):
    """把 132 字节打包结果按每行 12 字节打印为 static const uint8_t C 数组，name 为数组名、out 为字节列表。"""
    assert len(out) == 132, len(out)
    print("static const uint8_t %s[132] =\n{" % name)
    rows = [out[r:r + 12] for r in range(0, 132, 12)]
    for i, row in enumerate(rows):
        line = "    " + " ".join("0x%02X," % b for b in row)
        if i == len(rows) - 1:
            line = line.rstrip(",")
        print(line)
    print("};")


def main():
    """命令行入口：生成 RN 图标，打印 ASCII 预览与 bmp_rn_logo 的 132 字节 C 数组。"""
    cov = downsample(build_canvas())
    levels = [[quant(c) for c in row] for row in cov]
    show(levels)
    print("\nC array:\n")
    c_array("bmp_rn_logo", pack2bpp(levels))


if __name__ == "__main__":
    main()
