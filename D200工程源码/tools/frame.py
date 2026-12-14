#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""上位机协议帧小工具（AA 统一帧格式 / 协议 V1.0）：生成 / 校验协议帧。

用法（在 tools 目录下）：
  python frame.py 90                  # 导出全部历史（一条命令，工装直接连续推数据帧）
  python frame.py 86                  # 读氡气数据
  python frame.py 8D --time           # 校时：用当前时间自动填 4 字节
  python frame.py 8D 65ABF1C8         # 校时：手动指定 Unix 秒（大端 4 字节）
  python frame.py --check "AA 90 01 00 03 02 0E 6A E4 32 60 04 D2 00 6A E4 36 48 04 D2 01 03"
                                      # 校验 0x90 数据帧（自动识别新格式并解出记录）
  python frame.py --check "AA 8B 00 02 00 07 F1"   # 校验一个帧对不对
  python frame.py --list              # 列出常用命令

帧格式（AA 统一帧）：AA CMD STATUS LEN DATA... CHK
  STATUS 下行固定 00（固件忽略但参与校验）
  LEN    = DATA 字节数（0 = 无数据区）
  例外   ：0x90 数据帧不走此骨架（AA 90 包序 总条数2B 本包条数 LEN 记录... CHK）
校验    ：CHK = ~(CMD 之后全部字节 求和) + 1（低 8 位）
          即 CMD..CHK 全部字节相加（mod 256）= 0（0x90 数据帧同样适用）

注意：参数改动后必须重算校验，否则固件静默丢弃（不回错误帧）。
协议 V1.0：历史导出只有 0x90 一条命令，无确认帧，数据帧记录 7 字节
（时间戳 4B + 浓度×10 2B + 模组状态 1B）；0x8B 已删除（回 STATUS=02）。
0x86 应答 DATA 为 6 字节（D5=模组工作状态），两路浓度都无效时
为 STATUS=FF + LEN=1（仅带状态）；--check 会自动解读这两种帧。
"""
import sys
import time

# 命令 -> (名称, 默认 DATA 字节)
CMDS = {
    0x86: ("读氡气数据", "0000000000"),
    0x87: ("读工装状态", "0000000000"),
    0x88: ("写显示单位 D0", "0000000000"),
    0x89: ("写阈值 D0D1 预警 D2D3 报警", "0096019000"),
    0x8A: ("读阈值", "0000000000"),
    0x8C: ("清空历史", "0000000000"),
    0x8D: ("校时 D0..D3 Unix 秒大端", None),
    0x8E: ("读时间", "0000000000"),
    0x8F: ("立即采样一条（调试）", "0000000000"),
    0x90: ("导出全部历史（唯一导出指令）", "0000000000"),
    0x92: ("读三轴姿态", "0000000000"),
    0x93: ("读温湿度", "0000000000"),
    0x96: ("震动上报开关 D0=向模组(默认1) D1=向工装0x83事件(默认0)", "0100000000"),
}

NAMES = {0x81: "设备就绪（上行事件）", 0x82: "历史导出完成（上行事件）",
         0x83: "震动事件（上行，DATA 空通知，三口广播）"}

# 模组工作状态（协议 V2.3：0x86 应答 D5；STATUS=FF + LEN=1 时为 D0）
MOD_STATUS_TEXT = {
    0x00: "模组正常",
    0x01: "供电电源干扰大",
    0x02: "模块检测电路故障",
    0x03: "正在进行检测电路诊断",
    0xFF: "未知（上电后未收到模组状态帧）",
}


def checksum(b):
    """b 为不含校验字节的帧（任意长度，至少 AA CMD STATUS LEN）"""
    s = sum(b[1:]) & 0xFF
    return ((~s) + 1) & 0xFF


def build(cmd, data):
    """data 为 DATA 字节列表（可为空）"""
    if len(data) > 32:
        raise ValueError("DATA 最多 32 字节，当前 %d 个" % len(data))
    b = [0xAA, cmd, 0x00, len(data)] + list(data)
    return b + [checksum(b)]


def parse_hex(s):
    """支持 '00 96 01 90 00' / '0096019000' / '0x00,0x96' 三种写法"""
    for ch in (",", " ", "\t", "\n", "0x", "0X"):
        s = s.replace(ch, "")
    if len(s) % 2:
        raise ValueError("十六进制字符个数为奇数：%s" % s)
    return [int(s[i:i + 2], 16) for i in range(0, len(s), 2)]


def fmt(b):
    """把帧字节列表 b 格式化为空格分隔的两位大写十六进制串，如 AA 8B 00。"""
    return " ".join("%02X" % x for x in b)


def cmd_name(c):
    """按命令/事件码 c 查 CMDS 与 NAMES，返回中文名称，未收录则返回"未知"。"""
    return CMDS.get(c, (None,))[0] or NAMES.get(c, "未知")


def main():
    """命令行入口：解析 argv，支持 --list 列命令、--check 校验帧、十六进制命令码生成帧，打印帧字节与提示。"""
    args = sys.argv[1:]

    if not args or args[0] in ("-h", "--help"):
        print(__doc__)
        return

    if args[0] == "--list":
        for c in sorted(list(CMDS) + list(NAMES)):
            if c in CMDS:
                name, d = CMDS[c]
                print("0x%02X  %-28s DATA默认: %s" % (c, name, d if d else "(无)"))
            else:
                print("0x%02X  %-28s (上行事件)" % (c, NAMES[c]))
        return

    if args[0] == "--check":
        raw = " ".join(args[1:])
        b = parse_hex(raw)
        if len(b) < 5:
            print("帧太短（%d 字节），至少 AA CMD STATUS LEN CHK" % len(b))
            return 1
        if b[0] != 0xAA:
            print("帧头错: %02X（应为 AA），固件会静默丢弃" % b[0])
            return 1
        # ---- 0x90 数据帧：AA 90 包序 总条数2B 条数 LEN 记录(7B/条) CHK ----
        if b[1] == 0x90 and 1 <= b[2] <= 0x3F and len(b) >= 8 and b[6] == b[5] * 7:
            pkg, total, cnt, ln = b[2], (b[3] << 8) | b[4], b[5], b[6]
            if len(b) != 8 + ln:
                print("长度不符: 应共 %d 字节，实际 %d 字节" % (8 + ln, len(b)))
                return 1
            want = checksum(b[:-1])
            ok = (want == b[-1])
            print("帧      :", fmt(b), "(%d 字节)" % len(b))
            print("命令码  : 0x90 历史数据帧（APP 新格式，不走 STATUS/LEN 骨架）")
            print("包序    : %d（起始记录序号 %d）" % (pkg, (pkg - 1) * 5))
            print("总条数  : %d    本包: %d 条（LEN=%d = 7×条数）" % (total, cnt, ln))
            for i in range(cnt):
                p = 7 + i * 7
                ts = (b[p] << 24) | (b[p+1] << 16) | (b[p+2] << 8) | b[p+3]
                raw = (b[p+4] << 8) | b[p+5]
                st = b[p+6]
                val = "无效(FFFF)" if raw == 0xFFFF else "%.1f Bq/m3" % (raw / 10.0)
                lt = time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(ts)) if ts > 10**9 else "未校时"
                print("  记录%d : %08X  %s  %s  状态=%02X（%s）"
                      % ((pkg - 1) * 5 + i, ts, lt, val, st,
                         MOD_STATUS_TEXT.get(st, "未定义状态值")))
            print("校验    : 帧内 %02X / 应为 %02X  ->  %s"
                  % (b[-1], want, "OK" if ok else "错误，主机会丢弃"))
            return 0 if ok else 1
        ln = b[3]
        total = 4 + ln + 1
        if len(b) != total:
            print("长度不符: LEN=%d 应共 %d 字节，实际 %d 字节" % (ln, total, len(b)))
            return 1
        want = checksum(b[:-1])
        got = b[-1]
        ok = (want == got)
        print("帧      :", fmt(b), "(%d 字节)" % len(b))
        print("命令码  : 0x%02X  %s" % (b[1], cmd_name(b[1])))
        print("状态    : 0x%02X%s" % (b[2], "（下行固定 00）" if True else ""))
        print("数据    : %s" % (fmt(b[4:-1]) if ln else "(无)"))
        print("校验    : 帧内 %02X / 应为 %02X  ->  %s"
              % (got, want, "OK" if ok else "错误，固件会静默丢弃"))
        if b[1] == 0x86:
            if b[2] == 0xFF and ln == 1:
                st = b[4]
                print("解读    : 0x86 两路浓度都无效；模组工作状态 = %d（%s）"
                      % (st, MOD_STATUS_TEXT.get(st, "未定义状态值")))
            elif ln >= 6:
                dec = b[4]
                r4 = (b[5] << 8) | b[6]
                r24 = (b[7] << 8) | b[8]
                st = b[9]
                s4 = "无效(FFFF)" if r4 == 0xFFFF else ("%.*f Bq/m3" % (dec, r4 / (10 ** dec)))
                s24 = "无效(FFFF)" if r24 == 0xFFFF else ("%.*f Bq/m3" % (dec, r24 / (10 ** dec)))
                print("解读    : 0x86 4H=%s / 24H=%s（dec=%d）" % (s4, s24, dec))
                print("          模组工作状态 = %d（%s）"
                      % (st, MOD_STATUS_TEXT.get(st, "未定义状态值")))
            elif ln == 5:
                print("解读    : 0x86 旧版固件应答（LEN=5，不带模组工作状态）")
        if b[1] == 0x8B:
            print("解读    : 0x8B 读历史已删除（历史导出统一走 0x90），固件回 STATUS=02")
        if b[1] == 0x83 and ln == 0:
            print("解读    : 震动事件（DATA 空通知，发生了一次震动）")
            print("          三口广播；轴掩码/拍数/累计帧数用 0x94 D0=6 查询")
            print("          是否发本事件由 0x96 D1 控制（上电默认关）")
        return 0 if ok else 1

    # ---- 生成 ----
    try:
        cmd = int(args[0], 16)
    except ValueError:
        print("命令码要写十六进制，如 86 8B 8D 90")
        return 1

    data_str = CMDS.get(cmd, ("", "0000000000"))[1]
    for a in args[1:]:
        if a == "--time":
            t = int(time.time())
            data_str = "%02X%02X%02X%02X" % ((t >> 24) & 0xFF,
                                             (t >> 16) & 0xFF,
                                             (t >> 8) & 0xFF, t & 0xFF)
            print("# 当前 Unix = %d" % t)
        elif not a.startswith("--"):
            data_str = a

    data = parse_hex(data_str) if data_str else []
    b = build(cmd, data)
    print(fmt(b))

    # 帮助性提示
    print("# 0x%02X %s（LEN=%d）" % (cmd, cmd_name(cmd), len(data)))
    if cmd == 0x8B:
        if len(data) == 3:
            print("# 历史读取：start=%d cnt=%d" % ((data[0] << 8) | data[1], data[2]))
        elif len(data) == 2:
            print("# 历史汇总查询（D2=0 应写 3 字节：start 2 字节 + cnt）")
    if cmd == 0x90:
        print("# 无确认帧：发出后工装直接连续推 0x90 数据帧（包序 01 起，记录 7 字节含模组状态），")
        print("# 推完发 0x82 完成事件；没有历史记录时直接回 AA 90 FF 00 CHK。")
    if cmd == 0x8B:
        print("# 0x8B 读历史已删除（历史导出统一走 0x90），固件将回 STATUS=02。")
    return 0


if __name__ == "__main__":
    sys.exit(main())
