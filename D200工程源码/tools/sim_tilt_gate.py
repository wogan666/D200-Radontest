#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""震动姿态门控（方案 S，净位移判据）参数仿真。

复现 ui.c 里 ui_accel_tick 的门控算法：重力一阶低通 + 每 1s 窗计算
g 相对窗口起点的"净位移"，用来判断 UI_VIB_NET_TH_MG 能否把
"异常震动(该报，门开)" 和 "拿起/放下/翻转(不该报，门关)" 分开。

关键点：判净位移、不判路径累计。振动是往复运动，g 绕窗口起点打转，
净位移小——幅度再大、持续再久，门也不会关；姿态变化是单向的，净位移大。
（旧版按路径 Σ|Δg| 判，持续大幅振动每窗都超阈值，静默无限续期，
导致"大幅振动反而检测不到"。）

参数直接从 APP/include/ui.h 读取，改宏后重跑即可，不会与固件脱节。
窗口相位会取最坏情况（振动频率非整周期时净位移会泄漏）。

用法:
    python tools/sim_tilt_gate.py            # 跑默认场景表
    python tools/sim_tilt_gate.py 6 10 20    # 扫多个 G_TAU，看阈值怎么定
"""

import math
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
UI_H = os.path.join(HERE, '..', 'APP', 'include', 'ui.h')


def load_params():
    """从 ui.h 抠出宏值，缺省时用回退值"""
    try:
        txt = open(UI_H, encoding='utf-8').read()
    except OSError:
        txt = ''

    def mac(name, default):
        m = re.search(r'#define\s+%s\s+(\d+)' % name, txt)
        return int(m.group(1)) if m else default

    return {
        'TAU': mac('UI_VIB_G_TAU', 10),
        'WIN': mac('UI_VIB_TILT_WIN', 20),
        'TH': mac('UI_VIB_NET_TH_MG', 200),
        'DELTA': mac('UI_VIB_DELTA_MG', 20),
    }


def simulate(signal, ticks, tau, win):
    """按固件算法跑一遍：逐拍低通，返回每窗的净位移列表（取最坏窗口相位）"""
    worst = []
    for phase in range(win):          # 扫窗口相位，取各窗净位移的最大值
        g = [0.0, 0.0, 1000.0]
        ws = list(g)
        nets = []
        tick = 0
        for i in range(phase, phase + ticks):
            raw = signal(i)
            # C 的整数除法向零截断，这里用 int() 保持一致
            g[0] += int((raw[0] - g[0]) / tau)
            g[1] += int((raw[1] - g[1]) / tau)
            g[2] += int((raw[2] - g[2]) / tau)
            tick += 1
            if tick >= win:
                net = (abs(g[0] - ws[0]) + abs(g[1] - ws[1]) + abs(g[2] - ws[2]))
                nets.append(net)
                ws = list(g)
                tick = 0
        if len(worst) < len(nets):
            worst = nets
        for k, v in enumerate(nets):
            if k < len(worst):
                worst[k] = max(worst[k], v)
    return worst


def scenarios():
    """场景 -> (信号函数, 期望是否该被门控挡住)"""
    def sin(amp, f, base=1000):
        """Z 轴正弦振动，X/Y 静止（相位偏 0.3，避免窗口恰好整周期）"""
        return lambda i: (0, 0, int(base + amp * math.sin(2 * math.pi * f * i * 0.05 + 0.3)))

    return [
        ('静止(有噪声)',        lambda i: (0, 0, 1000),                          False),
        # ---- 持续振动：无论幅度/频率，门都必须保持打开（本次修复的核心） ----
        ('小幅振动 100mg@10Hz',  sin(100, 10),                                    False),
        ('大幅振动 500mg@5Hz',   sin(500, 5),                                     False),
        ('大幅振动 1000mg@3Hz',  sin(1000, 3),                                    False),
        ('手抖 1000mg@2Hz',     sin(1000, 2),                                    False),
        ('敲击 800mg 单次',      lambda i: (0, 0, 1800 if i % 50 == 0 else 1000),  False),
        # ---- 姿态变化：门必须关闭 ----
        ('慢拿起 2s',
         lambda i: (0, 0, 1000 if i < 40 else
                    (1000 - int(1000 * (i - 40) / 40) if i < 80 else 0)),        True),
        ('快拿起 1s',
         lambda i: (0, 0, 1000 - min(1000, int(1000 * (i % 20) / 20))),          True),
        ('放下(翻转)',
         lambda i: (0, 0, 0 if i % 40 >= 8 else 1000),                           True),
    ]


def run(tau, win, th, verbose=True):
    """按 tau/win/th 跑全部场景，取峰值净位移与阈值比较判定门控，verbose 时打印对照表，返回不符预期的场景数。"""
    rows = []
    for name, sig, expect_gated in scenarios():
        wins = simulate(sig, 240, tau, win)
        peak = max(wins) if wins else 0
        gated = peak > th
        rows.append((name, peak, expect_gated, gated, gated == expect_gated))

    if verbose:
        print('参数: TAU=%d  WIN=%d  NET_TH=%d   (窗 = %.1fs @20Hz)'
              % (tau, win, th, win * 0.05))
        print('%-24s %10s %8s %6s' % ('场景', '峰值净位移', '期望门控', '结果'))
        print('-' * 56)
        for name, peak, exp, got, ok in rows:
            print('%-24s %10d %8s %6s'
                  % (name, peak, '关' if exp else '开', '✓' if ok else '✗ 不符'))

    bad = [r for r in rows if not r[4]]
    if verbose:
        print('-' * 56)
        if bad:
            print('不通过 %d 项，需要调整 NET_TH（当前 %d）' % (len(bad), th))
        else:
            print('全部符合预期')
    return len(bad)


def main():
    """命令行入口：从 ui.h 读参数，带命令行参数则逐个扫 G_TAU 打印不符项，否则跑默认场景表并以失败数作退出码。"""
    p = load_params()

    if len(sys.argv) > 1:
        # 扫一组 G_TAU，阈值保持 ui.h 里的值
        print('扫描 G_TAU（阈值固定 %d）:' % p['TH'])
        print('%-8s %s' % ('TAU', '不符合项'))
        for a in sys.argv[1:]:
            print('%-8s %d' % (a, run(int(a), p['WIN'], p['TH'], verbose=False)))
        print()
        print('提示: 不符项为 0 且余量最大者最佳；余量看各场景峰值到阈值的距离。')
        return 0

    fail = run(p['TAU'], p['WIN'], p['TH'])
    return 1 if fail else 0


if __name__ == '__main__':
    sys.exit(main())
