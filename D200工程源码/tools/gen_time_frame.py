#!/usr/bin/env python3
"""生成 0x8D 校时帧（PC 侧工具）。
用法：python gen_time_frame.py          -> 用当前时刻生成
     （帧只在几分钟内有效，过期重跑一次即可）"""
import time
import datetime

ts = int(time.time())
f = [0xAA, 0x8D, 0x00, 0x05,
     (ts >> 24) & 0xFF, (ts >> 16) & 0xFF, (ts >> 8) & 0xFF, ts & 0xFF, 0x00]
chk = (-sum(f[1:9])) & 0xFF          # 字节1..8求和取反加一
f.append(chk)

print(datetime.datetime.fromtimestamp(ts).strftime("校准时刻: %Y-%m-%d %H:%M:%S"))
print("校时帧:", " ".join("%02X" % b for b in f))
