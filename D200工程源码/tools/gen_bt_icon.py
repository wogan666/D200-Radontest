#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""生成标准蓝牙符号 16x20 的 2bit 抗锯齿掩膜（4 级透明度：0 / 35% / 65% / 100%）。

几何采用通用线性蓝牙图标（Feather / Material 同族骨架）：
  竖线      T(8.0,0.5)  -> B(8.0,18.5)
  顶部斜线  T           -> UR(13.0,5.0)      向右下，连到右上顶点
  长对角 1  UL(3.0,5.0) -> LR(13.0,14.0)     穿过中心，左下端即左侧尖角
  长对角 2  UR(13.0,5.0)-> LL(3.0,14.0)      穿过中心
  底部斜线  LR          -> B                 从右下顶点收回底部

线宽 2px，8x 超采样算线段覆盖率后量化为 4 级，圆头端帽。

用法: python gen_bt_icon.py      # 打印像素图与 C 数组
"""
W, H = 16, 20
SS = 8           # 每轴采样数
HALF_W = 1.0     # 半线宽 -> 2px（竖线中心对齐像素边界，保证 2 列实心）
T = (8.0, 0.5)
B = (8.0, 18.5)
UR = (13.0, 5.0)
LR = (13.0, 14.0)
UL = (3.0, 5.0)
LL = (3.0, 14.0)

SEGS = [(T, B), (T, UR), (UL, LR), (UR, LL), (LR, B)]


def seg_dist(px, py, a, b):
    """算采样点 (px,py) 到线段 a-b 的最短距离，供 8 倍超采样求覆盖率使用。"""
    ax, ay = a
    bx, by = b
    dx, dy = bx - ax, by - ay
    l2 = dx * dx + dy * dy
    t = ((px - ax) * dx + (py - ay) * dy) / l2
    t = max(0.0, min(1.0, t))
    ex, ey = ax + t * dx, ay + t * dy
    return ((px - ex) ** 2 + (py - ey) ** 2) ** 0.5


def build():
    """逐像素 8x8 超采样算线段覆盖率并量化为 0~3 电平，返回 16x20 的 2bit 网格。"""
    grid = [[0] * W for _ in range(H)]
    for y in range(H):
        for x in range(W):
            cov = 0
            for sy in range(SS):
                for sx in range(SS):
                    px = x + (sx + 0.5) / SS
                    py = y + (sy + 0.5) / SS
                    if min(seg_dist(px, py, a, b) for a, b in SEGS) <= HALF_W:
                        cov += 1
            c = cov / float(SS * SS)
            grid[y][x] = 3 if c >= 0.875 else (2 if c >= 0.625 else (1 if c >= 0.375 else 0))
    return grid


def pack(grid):
    """把网格每行每 4 个 2bit 电平按 MSB 在前拼成 1 字节，返回 16 行×4 字节共 80 字节列表。"""
    out = []
    for y in range(H):
        for blk in range(W // 4):
            byte = 0
            for i in range(4):
                byte |= (grid[y][blk * 4 + i] & 3) << (6 - i * 2)
            out.append(byte)
    return out


def main():
    """命令行入口：打印蓝牙图标 ASCII 像素图与 80 字节 C 数组，并断言数组长度为 80。"""
    grid = build()
    print("/* %dx%d pixel map */" % (W, H))
    for y in range(H):
        print("".join("##" if v == 3 else ("++" if v == 2 else (".." if v == 1 else "  "))
                      for v in grid[y]))
    out = pack(grid)
    print("\nC array (%d bytes):" % len(out))
    for r in range(H):
        print("    " + " ".join("0x%02X," % b for b in out[r * 4:r * 4 + 4]))
    assert len(out) == 80


if __name__ == "__main__":
    main()
