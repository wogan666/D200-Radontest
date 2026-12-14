#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""按 ui.c 的真实位图与 font8x16.c 的真实字库，离线渲染 160x80 屏预览。

用途：改动 UI 后不烧录就能核对排版、遮挡、图标观感。
    python ui_preview.py            # 输出若干状态的 PNG 与顶栏 ASCII

位图/坐标常量直接从 ui.c 正则提取，避免预览与固件脱节。
"""
import os
import re
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
UI_C = os.path.join(ROOT, "APP", "ui.c")
FONT_C = os.path.join(ROOT, "Driver", "font8x16.c")

W, H = 160, 80

# ---- 配色（与 ui.c 一致） ----
UI_BG = 0x2945
UI_TEXT = 0xFFFF
UI_DIM = 0x8C51
UI_WARN = 0xFD20
UI_ALARM = 0xF800
UI_BT_BLUE = 0x3D5F


def rgb565(v):
    """把 RGB565 值 v 拆成 (r,g,b) 各 8 位元组，供写 PNG 使用。"""
    r = ((v >> 11) & 0x1F) * 255 // 31
    g = ((v >> 5) & 0x3F) * 255 // 63
    b = (v & 0x1F) * 255 // 31
    return (r, g, b)


def blend565(bg, fg, a):
    """按 alpha 权重 a（0~255）把前景 fg 混合到背景 bg，返回 RGB565 值，用于抗锯齿灰阶。"""
    ia = 255 - a
    r = (((bg >> 11) & 0x1F) * ia + ((fg >> 11) & 0x1F) * a) // 255
    g = (((bg >> 5) & 0x3F) * ia + ((fg >> 5) & 0x3F) * a) // 255
    b = ((bg & 0x1F) * ia + (fg & 0x1F) * a) // 255
    return (r << 11) | (g << 5) | b


def load_ui():
    """从 ui.c 正则提取 bmp_* 位图数组与 UI_* 坐标宏，返回配置字典并校验各数组长度。"""
    src = open(UI_C, encoding="utf-8", errors="ignore").read()

    def arr(name):
        m = re.search(r"%s\s*\[\s*\d*\s*\]\s*=\s*\{(.*?)\};" % re.escape(name), src, re.S)
        if not m:
            raise SystemExit("ui.c 里找不到数组 %s" % name)
        return [int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{2})", m.group(1))]

    def macro(name):
        m = re.search(r"#define\s+%s\s+(\d+)" % re.escape(name), src)
        if not m:
            raise SystemExit("ui.c 里找不到宏 %s" % name)
        return int(m.group(1))

    cfg = {
        "rn_logo": arr("bmp_rn_logo"),
        "bt": arr("bmp_bt_aa"),
        "sup3": arr("bmp_sup3"),
        "celsius": arr("bmp_celsius"),
        "RN_X": macro("UI_RN_X"), "RN_Y": macro("UI_RN_Y"),
        "BT_X": macro("UI_BT_X"), "BT_Y": macro("UI_BT_Y"),
        "BT_W": macro("UI_BT_W"), "BT_H": macro("UI_BT_H"),
        "RANGE_X": macro("UI_RANGE_X"), "RANGE_Y": macro("UI_RANGE_Y"),
        "UNIT_X": macro("UI_UNIT_X"), "UNIT_Y": macro("UI_UNIT_Y"),
        "SUP3_X": macro("UI_SUP3_X"), "SUP3_Y": macro("UI_SUP3_Y"),
        "NUM3_Y": macro("UI_NUM_SCALE3_Y"),
        "NUM_Y": macro("UI_NUM_Y"),
        "TH_X": macro("UI_TH_X"), "TH_T_Y": macro("UI_TH_T_Y"),
        "TH_H_Y": macro("UI_TH_H_Y"), "TH_W": macro("UI_TH_CLEAR_W"),
    }
    assert len(cfg["rn_logo"]) == 132, len(cfg["rn_logo"])
    assert len(cfg["bt"]) == 80, len(cfg["bt"])
    assert len(cfg["sup3"]) == 10, len(cfg["sup3"])
    assert len(cfg["celsius"]) == 16, len(cfg["celsius"])
    return cfg


def load_font():
    """从 font8x16.c 正则提取 95 个 8x16 字形，每个为 16 行位图字节列表。"""
    src = open(FONT_C, encoding="utf-8", errors="ignore").read()
    glyphs = []
    for m in re.finditer(r"\{\s*((?:0x[0-9A-Fa-f]{2}\s*,\s*){15}0x[0-9A-Fa-f]{2})\s*\}", src):
        glyphs.append([int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{2})", m.group(1))])
    if len(glyphs) < 95:
        raise SystemExit("字库解析异常，只有 %d 个字形" % len(glyphs))
    return glyphs[:95]


class Screen:
    def __init__(self, bg=UI_BG):
        self.buf = [[bg] * W for _ in range(H)]

    def rect(self, x, y, w, h, c):
        for yy in range(y, y + h):
            if 0 <= yy < H:
                for xx in range(x, x + w):
                    if 0 <= xx < W:
                        self.buf[yy][xx] = c

    def mono(self, x, y, w, h, data, fg, bg, scale=1):
        stride = (w + 7) // 8
        for yy in range(h):
            for xx in range(w):
                bit = (data[yy * stride + (xx >> 3)] >> (7 - (xx & 7))) & 1
                c = fg if bit else bg
                self.rect(x + xx * scale, y + yy * scale, scale, scale, c)

    def text(self, x, y, s, fg, bg, scale, font):
        for i, ch in enumerate(s):
            g = font[min(max(ord(ch) - 0x20, 0), 94)]
            self.mono(x + i * 8 * scale, y, 8, 16, g, fg, bg, scale)

    def aa(self, x, y, w, h, mask, fg):
        cols = [None, blend565(UI_BG, fg, 89), blend565(UI_BG, fg, 166), fg]
        stride = (w + 3) // 4
        for yy in range(h):
            for xx in range(w):
                v = mask[yy * stride + (xx >> 2)]
                lvl = (v >> (6 - (xx & 3) * 2)) & 3
                if lvl:                      # 0 级 = 透明，不覆盖下层
                    self.buf[y + yy][x + xx] = cols[lvl]

    def bt(self, cfg, connected):
        fg = UI_BT_BLUE if connected else UI_DIM
        self.rect(cfg["BT_X"] - 2, 0, cfg["BT_W"] + 4, 22, UI_BG)
        self.aa(cfg["BT_X"], cfg["BT_Y"], cfg["BT_W"], cfg["BT_H"], cfg["bt"], fg)

    def rn(self, cfg):
        # 2bit 抗锯齿掩膜 22x22：与蓝牙图标同观感
        self.aa(cfg["RN_X"], cfg["RN_Y"], 22, 22, cfg["rn_logo"], UI_TEXT)

    def save(self, path, scale=4):
        rows = []
        for y in range(H * scale):
            row = bytearray(b"\x00")
            for x in range(W * scale):
                row += bytes(rgb565(self.buf[y // scale][x // scale]))
            rows.append(bytes(row))
        raw = b"".join(rows)

        def chunk(t, d):
            return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

        hdr = struct.pack(">IIBBBBB", W * scale, H * scale, 8, 2, 0, 0, 0)
        with open(path, "wb") as f:
            f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", hdr)
                    + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))

    def ascii_header(self, y0=0, y1=22):
        chars = " .:-=+*#%@"
        out = []
        for y in range(y0, y1):
            line = ""
            for x in range(W):
                r, g, b = rgb565(self.buf[y][x])
                lum = (r * 299 + g * 587 + b * 114) // 1000
                line += chars[min(len(chars) - 1, lum * len(chars) // 256)]
            out.append("%02d %s" % (y, line))
        return "\n".join(out)


def scene(cfg, font, name, range_txt, unit_txt, num, connected, t, h):
    """按给定量程/单位/数值/温湿度/蓝牙状态渲染一屏并保存 preview_<name>.png，返回 Screen 与路径。"""
    s = Screen()
    s.rn(cfg)
    s.bt(cfg, connected)
    s.rect(cfg["RANGE_X"] - 4, 0, 40, 22, UI_BG)
    s.text(cfg["RANGE_X"], cfg["RANGE_Y"], range_txt, UI_TEXT, UI_BG, 1, font)
    s.rect(cfg["UNIT_X"] - 4, 0, 46, 22, UI_BG)
    s.text(cfg["UNIT_X"], cfg["UNIT_Y"], unit_txt, UI_TEXT, UI_BG, 1, font)
    if unit_txt == "Bq/m":                       # PCi/L 无上标
        s.mono(cfg["SUP3_X"], cfg["SUP3_Y"], 6, 10, cfg["sup3"], UI_TEXT, UI_BG)
    s.rect(0, cfg["NUM_Y"], 128, 80 - cfg["NUM_Y"], UI_BG)
    s.text(8, cfg["NUM3_Y"], num, UI_TEXT, UI_BG, 3, font)
    s.rect(W - cfg["TH_W"], cfg["NUM_Y"], cfg["TH_W"], 48, UI_BG)

    # 温度行：数字 + 自绘 ℃ 字形（8x16，与 % 同宽同底），右对齐
    nt = len(t)
    x = 160 - (nt + 1) * 8
    s.text(x, cfg["TH_T_Y"], t, UI_TEXT, UI_BG, 1, font)
    s.mono(x + nt * 8, cfg["TH_T_Y"], 8, 16, cfg["celsius"], UI_TEXT, UI_BG)

    # 湿度行（右对齐，与温度行等宽）
    x = 160 - len(h) * 8
    s.text(x, cfg["TH_H_Y"], h, UI_TEXT, UI_BG, 1, font)
    path = os.path.join(ROOT, "preview_%s.png" % name)
    s.save(path)
    return s, path


def main():
    """命令行入口：加载 ui.c 位图与字库，逐个渲染预置状态 PNG，并对 bq_4h 打印顶栏 ASCII。"""
    cfg = load_ui()
    font = load_font()
    print("BT %dx%d at (%d,%d)  row bytes=%d" % (cfg["BT_W"], cfg["BT_H"], cfg["BT_X"], cfg["BT_Y"],
                                                 len(cfg["bt"]) // cfg["BT_H"]))
    cases = [
        ("bq_4h", "4H", "Bq/m", "18989", True, "23", "45%"),
        ("bq_off", "4H", "Bq/m", "187", False, "23", "45%"),
        ("pci_24h", "24H", "PCi/L", "540.5", True, "-5", "100%"),
        ("pci_5c", "4H", "PCi/L", "48.6", True, "5", "45%"),
        ("bq_m15", "4H", "Bq/m", "88", True, "-15", "45%"),
    ]
    for name, rt, ut, num, conn, t, h in cases:
        s, path = scene(cfg, font, name, rt, ut, num, conn, t, h)
        print("\n--- %s  -> %s" % (name, os.path.basename(path)))
        if name == "bq_4h":
            print(s.ascii_header())


if __name__ == "__main__":
    main()
